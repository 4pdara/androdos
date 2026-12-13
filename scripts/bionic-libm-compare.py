"""Compare the source-built libm.so bit for bit with Google's prebuilt x86_64 libm.so (CI only).

Google's x86_64 bionic (linker64, libc.so, libm.so, libdl.so, ...) and
/system/lib64/libz.so (for scripts/bionic-libz-compare.py) are taken
from the official Android 16 emulator system image pinned in
art/framework/bionic-google-reference.lock.json (SHA-1 from the SDK
repository XML, plus SHA-256 of the zip and of every extracted file), the same
path as tools/research/bionic/fetch_bionic.sh (archived research probe):
system.img (GPT) -> super (liblp) -> system (ext4) -> com.android.runtime.apex
-> apex_payload.img (ext4).  Only the extracted files are cached; they are
never copied into the output directory or any uploaded artifact.

A small x86_64 Android test executable is built with the NDK.  It calls the
libm functions (double, float and long double variants exported by Google's
libm.so) over a fixed deterministic grid (normal values, edges, subnormals,
+-0, +-inf, NaNs, large arguments, pseudo-random bit patterns) in all four
rounding modes and prints every result and the raised floating-point
exception flags as hex bit patterns.  It is run on the Linux host with
Android's own linker64 and libc.so from the image, once with Google's libm.so
and once with ours, and the outputs are compared line by line.  Any
difference fails unless it is recorded in
art/framework/bionic-libm-compare-allowed.json with an explanation.
"""
import argparse,hashlib,importlib.util,json,os,random,re,shutil,struct,subprocess,sys,urllib.request,zipfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/framework/bionic-google-reference.lock.json'
ALLOWED=ROOT/'art/framework/bionic-libm-compare-allowed.json'
spec=importlib.util.spec_from_file_location('bionic_libm_build',ROOT/'scripts/bionic-libm-build.py')
build=importlib.util.module_from_spec(spec);spec.loader.exec_module(build)
require=build.require;sha=build.sha

# ---------------------------------------------------------------- reference binaries
SECTOR=512
def read_at(f,pos,size):
    f.seek(pos);data=f.read(size);require(len(data)==size,'Short read in system image');return data
def system_partition(f,out):
    """GPT -> super -> liblp 'system' (linear extents), read with ascending offsets only."""
    header=read_at(f,SECTOR,92);require(header[:8]==b'EFI PART','Not a GPT disk')
    lba=struct.unpack_from('<Q',header,72)[0];count,size=struct.unpack_from('<II',header,80)
    table=read_at(f,lba*SECTOR,count*size);parts={}
    for i in range(count):
        e=table[i*size:(i+1)*size]
        if e[:16]==b'\0'*16:continue
        first,last=struct.unpack_from('<QQ',e,32);parts[e[56:128].decode('utf-16le').rstrip('\0')]=first*SECTOR
    require('super' in parts,'No super partition');base=parts['super']
    require(struct.unpack_from('<I',read_at(f,base+4096,4096),0)[0]==0x616C4467,'No liblp geometry')
    head=read_at(f,base+3*4096,256);magic,major,minor,head_size=struct.unpack_from('<IHHI',head,0);require(magic==0x414C5030,'No liblp metadata')
    tables=read_at(f,base+3*4096+head_size,struct.unpack_from('<I',head,44)[0])
    desc=[struct.unpack_from('<III',head,80+12*i) for i in range(4)]
    extents=[struct.unpack_from('<QIQI',tables,desc[1][0]+i*desc[1][2]) for i in range(desc[1][1])]
    wanted=None
    for i in range(desc[0][1]):
        o=desc[0][0]+i*desc[0][2]
        if tables[o:o+36].rstrip(b'\0').decode()=='system':_,first,num,_=struct.unpack_from('<IIII',tables,o+36);wanted=extents[first:first+num]
    require(wanted,'No system partition');pos=f.tell()
    with open(out,'wb') as o:
        for sectors,kind,data,_ in sorted(wanted,key=lambda e:e[2]):
            require(kind==0,'Non-linear extent');start=base+data*SECTOR;require(start>=pos,'Unexpected extent order')
            f.seek(start);left=sectors*SECTOR
            while left:
                chunk=f.read(min(left,1<<24));require(chunk,'Short read');o.write(chunk);left-=len(chunk)
            pos=f.tell()
def debugfs_dump(image,inside,dest):
    tool=shutil.which('debugfs') or next((p for p in ('/usr/sbin/debugfs','/sbin/debugfs') if os.path.exists(p)),None);require(tool,'debugfs (e2fsprogs) required')
    subprocess.run([tool,'-R','dump %s %s'%(inside,dest),str(image)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,check=True)
    require(Path(dest).is_file() and Path(dest).stat().st_size>0,'Cannot extract '+inside)
# Files of the system partition itself (the rest come from the runtime APEX).
SYSTEM_FILES=(('ld-android.so','/system/lib64/ld-android.so'),('libz.so','/system/lib64/libz.so'))
def reference(cache,work,lock):
    cache.mkdir(parents=True,exist_ok=True)
    def valid():return all((cache/n).is_file() and sha(cache/n)==h for n,h in lock['files'].items())
    if valid():return 'cache'
    work.mkdir(parents=True,exist_ok=True);zpath=work/'image.zip'
    xml=urllib.request.urlopen(lock['repository_xml'],timeout=60).read().decode()
    require('<checksum type="sha1">%s</checksum>'%lock['sha1'] in xml and Path(lock['url']).name in xml,'Repository XML no longer lists the pinned image')
    h1=hashlib.sha1();h256=hashlib.sha256();total=0
    for attempt in range(4):
        try:
            with urllib.request.urlopen(lock['url'],timeout=120) as r,open(zpath,'wb') as o:
                h1=hashlib.sha1();h256=hashlib.sha256();total=0
                while True:
                    chunk=r.read(1<<22)
                    if not chunk:break
                    o.write(chunk);h1.update(chunk);h256.update(chunk);total+=len(chunk)
            break
        except OSError:
            if attempt==3:raise
    require(total==lock['bytes'] and h1.hexdigest()==lock['sha1'] and h256.hexdigest()==lock['sha256'],'Changed system image')
    part=work/'system.ext4'
    with zipfile.ZipFile(zpath) as z,z.open('x86_64/system.img') as f:system_partition(f,part)
    zpath.unlink();apex=work/'runtime.apex'
    debugfs_dump(part,'/system/apex/com.android.runtime.apex',apex)
    for n,inside in SYSTEM_FILES:debugfs_dump(part,inside,cache/n)
    part.unlink()
    with zipfile.ZipFile(apex) as z:z.extract('apex_payload.img',work)
    payload=work/'apex_payload.img'
    for n in ('libc.so','libm.so','libdl.so','libdl_android.so'):debugfs_dump(payload,'/lib64/bionic/'+n,cache/n)
    debugfs_dump(payload,'/bin/linker64',cache/'linker64');apex.unlink();payload.unlink()
    require(valid(),'Extracted reference files do not match the pinned SHA-256');return 'downloaded'

def dynamic_symbols(readelf,path):
    """({exported name: version node}, {imported names}) of a shared library."""
    exp={};imp=set()
    for line in build.run([readelf,'--dyn-syms','-W',path]).splitlines():
        f=line.split()
        if len(f)<8 or not f[0].rstrip(':').isdigit() or f[4] not in ('GLOBAL','WEAK'):continue
        base=f[7].split('@')[0]
        if f[6]=='UND':imp.add(base)
        else:exp[base]=f[7][len(base):].lstrip('@')
    return exp,imp

# ---------------------------------------------------------------- test program
UNARY='sin cos tan asin acos atan sinh cosh tanh asinh acosh atanh exp exp2 expm1 log log2 log10 log1p logb sqrt cbrt floor ceil round trunc rint nearbyint erf erfc lgamma tgamma fabs significand gamma j0 j1 y0 y1'.split()
BINARY='atan2 pow hypot fmod remainder fmax fmin fdim copysign nextafter drem scalb'.split()
OTHER={'fma':'t','lrint':'L','llrint':'Q','lround':'L','llround':'Q','ilogb':'I','frexp':'frexp','ldexp':'ldexp','scalbn':'ldexp',
       'scalbln':'scalbln','modf':'modf','remquo':'remquo','sincos':'sincos','lgamma_r':'lgamma_r','gamma_r':'lgamma_r','jn':'jn','yn':'jn','nexttoward':'ntw',
       'finite':'I','__signbit':'I','nan':'nan',
       'cabs':'cr','carg':'cr','cimag':'cr','creal':'cr','cpow':'cb'}
for _c in 'cacos cacosh casin casinh catan catanh ccos ccosh cexp clog conj cproj csin csinh csqrt ctan ctanh'.split():OTHER[_c]='cu'
TYPES={'d':('double','','D'),'f':('float','f','F'),'l':('long double','l','X')}
PROTO={'u':'T %s(T);','b':'T %s(T,T);','t':'T %s(T,T,T);','L':'long %s(T);','Q':'long long %s(T);','I':'int %s(T);','frexp':'T %s(T,int*);',
       'ldexp':'T %s(T,int);','scalbln':'T %s(T,long);','modf':'T %s(T,T*);','remquo':'T %s(T,T,int*);','sincos':'void %s(T,T*,T*);',
       'lgamma_r':'T %s(T,int*);','jn':'T %s(int,T);','ntw':'T %s(T,long double);','nan':'T %s(const char*);',
       'cr':'T %s(T _Complex);','cu':'T _Complex %s(T _Complex);','cb':'T _Complex %s(T _Complex,T _Complex);'}

def grids():
    rng=random.Random(20261207)
    def d2b(x):return struct.unpack('<Q',struct.pack('<d',x))[0]
    special=[0.0,5e-324,2.2250738585072009e-308,2.2250738585072014e-308,1e-300,1e-20,1e-8,1e-5,0.1,0.25,0.5,0.7,0.9999999999999999,1.0,
             1.0000000000000002,1.5,2.0,2.5,3.0,0.7853981633974483,1.5707963267948966,3.141592653589793,6.283185307179586,3.7,10.0,20.5,
             100.0,171.6,700.0,709.78,710.0,745.2,1e5,1e10,4503599627370495.5,4503599627370496.0,9007199254740993.0,1e22,1e300,
             1.7976931348623157e308,float('inf')]
    dbits=[]
    for x in special:dbits+=[d2b(x),d2b(-x)]
    dbits+=[0x7ff8000000000000,0xfff8000000000000,0x7ff8000000000123,0x7ff4000000000000]
    dbits+=[rng.getrandbits(64) for _ in range(120)]+[d2b(rng.uniform(-20,20)) for _ in range(120)]+[d2b(rng.uniform(-1e6,1e6)) for _ in range(40)]
    def f2b(x):return struct.unpack('<I',struct.pack('<f',x))[0]
    fspecial=[0.0,1.401298464324817e-45,1.1754942106924411e-38,1.1754943508222875e-38,1e-30,1e-8,1e-5,0.1,0.25,0.5,0.7,0.99999994,1.0,
              1.0000001,1.5,2.0,2.5,3.0,0.78539816,1.5707964,3.1415927,6.2831855,3.7,10.0,20.5,35.04,88.72,89.0,103.0,1e5,8388607.5,
              8388608.0,16777217.0,1e20,3.4028234663852886e38,float('inf')]
    fbits=[]
    for x in fspecial:fbits+=[f2b(x),f2b(-x)]
    fbits+=[0x7fc00000,0xffc00000,0x7fc00123,0x7fa00000]
    fbits+=[rng.getrandbits(32) for _ in range(120)]+[f2b(rng.uniform(-20,20)) for _ in range(120)]+[f2b(rng.uniform(-1e5,1e5)) for _ in range(40)]
    small=list(range(0,len(special)*2,3))+[len(special)*2,len(special)*2+3]   # ~30 values for pair grids
    pairs=[(i,j) for i in small for j in small]+[(rng.randrange(len(dbits)),rng.randrange(len(dbits))) for _ in range(500)]
    tiny=small[::3]
    triples=[(i,j,k) for i in tiny for j in tiny for k in tiny]+[tuple(rng.randrange(len(dbits)) for _ in range(3)) for _ in range(400)]
    fsmall=[i for i in small if i<len(fbits)]
    fpairs=[(i,j) for i in fsmall for j in fsmall]+[(rng.randrange(len(fbits)),rng.randrange(len(fbits))) for _ in range(500)]
    ftriples=[(i,j,k) for i in fsmall[::3] for j in fsmall[::3] for k in fsmall[::3]]+[tuple(rng.randrange(len(fbits)) for _ in range(3)) for _ in range(400)]
    return dbits,fbits,pairs,triples,fpairs,ftriples

def program(available):
    dbits,fbits,pairs,triples,fpairs,ftriples=grids();tests=[]
    for t in 'dfl':
        for base in UNARY+BINARY+list(OTHER):
            name=base+TYPES[t][1]
            if base in ('lgamma_r','gamma_r'):name=base[:-2]+TYPES[t][1]+'_r'
            if name in available:tests.append((name,'u' if base in UNARY else 'b' if base in BINARY else OTHER[base],t))
    c=['#include <dlfcn.h>','#include <fenv.h>','#include <stdint.h>','#include <stdio.h>','#include <string.h>',
       'static const uint64_t DB[]={%s};'%','.join('0x%016xULL'%b for b in dbits),'static const uint32_t FB[]={%s};'%','.join('0x%08xU'%b for b in fbits),
       'static const int P2[][2]={%s};'%','.join('{%d,%d}'%p for p in pairs),'static const int P3[][3]={%s};'%','.join('{%d,%d,%d}'%p for p in triples),
       'static const int F2[][2]={%s};'%','.join('{%d,%d}'%p for p in fpairs),'static const int F3[][3]={%s};'%','.join('{%d,%d,%d}'%p for p in ftriples),
       'static const int IN[]={-2000,-1075,-1074,-1022,-150,-60,-1,0,1,2,52,127,1023,1024,2000};',
       'static const int JN[]={-3,0,1,2,5,40};',
       'static const char*const NS[]={"","0","1","0x123","123abc","nan","-1","0xffffffffffffffffffff","garbage"};',
       'extern int signgam;',
       '#define N(a) (int)(sizeof(a)/sizeof(a[0]))',
       'static double gd(int i){double x;memcpy(&x,&DB[i],8);return x;}',
       'static float gf(int i){float x;memcpy(&x,&FB[i],4);return x;}',
       'static long double gl(int i){return (long double)gd(i);}',
       'static void pd(double x){uint64_t b;memcpy(&b,&x,8);printf(" %016llx",(unsigned long long)b);}',
       'static void pf(float x){uint32_t b;memcpy(&b,&x,4);printf(" %08x",b);}',
       'static void pl(long double x){uint64_t b[2];memset(b,0,16);memcpy(b,&x,sizeof(x));printf(" %016llx%016llx",(unsigned long long)b[1],(unsigned long long)b[0]);}',
       'static const int MODES[]={FE_TONEAREST,FE_UPWARD,FE_DOWNWARD,FE_TOWARDZERO};',
       'static int mode;',
       '#define BEGIN(name) feclearexcept(FE_ALL_EXCEPT);',
       '#define END() printf(" | %02x\\n",fetestexcept(FE_ALL_EXCEPT));']
    for name,kind,t in tests:
        c.append('extern '+PROTO[kind].replace('T',TYPES[t][0])%name)
    c.append('int main(void){Dl_info info;if(!dladdr((void*)&%s,&info)||!info.dli_fname)return 2;printf("LIBM %%s\\n",info.dli_fname);'%tests[0][0])
    c.append('for(int m=0;m<4;m++){mode=m;if(fesetround(MODES[m]))return 3;')
    for name,kind,t in tests:
        g={'d':'gd','f':'gf','l':'gl'}[t];p={'d':'pd','f':'pf','l':'pl'}[t];T=TYPES[t][0];cnt='N(FB)' if t=='f' else 'N(DB)'
        two='F2' if t=='f' else 'P2';three='F3' if t=='f' else 'P3'
        head='printf("%%d %s",m);'%name
        sg='printf(" %d",signgam);' if name in ('lgamma','lgammaf','lgammal','gamma','gammaf') else ''
        if kind=='u':body='for(int i=0;i<%s;i++){%s x=%s(i);%sBEGIN();%s r=%s(x);%s(x);printf(" =");%s(r);%sEND();}'%(cnt,T,g,head,T,name,p,p,sg)
        elif kind in ('cr','cu'):
            out='%s(r);'%p if kind=='cr' else '%s(__real__ r);%s(__imag__ r);'%(p,p)
            body='for(int i=0;i<N(%s);i++){%s _Complex z;__real__ z=%s(%s[i][0]);__imag__ z=%s(%s[i][1]);%sBEGIN();%s r=%s(z);%s(__real__ z);%s(__imag__ z);printf(" =");%sEND();}'%(two,T,g,two,g,two,head,T+(' _Complex' if kind=='cu' else ''),name,p,p,out)
        elif kind=='cb':
            body='for(int i=0;i<N(%s);i+=2){%s _Complex z,w;__real__ z=%s(%s[i][0]);__imag__ z=%s(%s[i][1]);__real__ w=%s(%s[(i+1)%%N(%s)][0]);__imag__ w=%s(%s[(i+1)%%N(%s)][1]);%sBEGIN();%s _Complex r=%s(z,w);%s(__real__ z);%s(__imag__ z);%s(__real__ w);%s(__imag__ w);printf(" =");%s(__real__ r);%s(__imag__ r);END();}'%(two,T,g,two,g,two,g,two,two,g,two,two,head,T,name,p,p,p,p,p,p)
        elif kind=='nan':body='for(int i=0;i<N(NS);i++){%sprintf(" \\"%%s\\"",NS[i]);BEGIN();%s r=%s(NS[i]);printf(" =");%s(r);END();}'%(head,T,name,p)
        elif kind=='b':body='for(int i=0;i<N(%s);i++){%s x=%s(%s[i][0]),y=%s(%s[i][1]);%sBEGIN();%s r=%s(x,y);%s(x);%s(y);printf(" =");%s(r);END();}'%(two,T,g,two,g,two,head,T,name,p,p,p)
        elif kind=='t':body='for(int i=0;i<N(%s);i++){%s x=%s(%s[i][0]),y=%s(%s[i][1]),z=%s(%s[i][2]);%sBEGIN();%s r=%s(x,y,z);%s(x);%s(y);%s(z);printf(" =");%s(r);END();}'%(three,T,g,three,g,three,g,three,head,T,name,p,p,p,p)
        elif kind in ('L','Q','I'):
            R={'L':'long','Q':'long long','I':'int'}[kind]
            body='for(int i=0;i<%s;i++){%s x=%s(i);%sBEGIN();%s r=%s(x);%s(x);printf(" = %%016llx",(unsigned long long)(long long)r);END();}'%(cnt,T,g,head,R,name,p)
        elif kind=='frexp':body='for(int i=0;i<%s;i++){%s x=%s(i);int e=0;%sBEGIN();%s r=%s(x,&e);%s(x);printf(" =");%s(r);printf(" %%d",e);END();}'%(cnt,T,g,head,T,name,p,p)
        elif kind in ('ldexp','scalbln'):
            A='long' if kind=='scalbln' else 'int'
            body='for(int i=0;i<%s;i+=3)for(int k=0;k<N(IN);k++){%s x=%s(i);%sBEGIN();%s r=%s(x,(%s)IN[k]);%s(x);printf(" %%d =",IN[k]);%s(r);END();}'%(cnt,T,g,head,T,name,A,p,p)
        elif kind=='modf':body='for(int i=0;i<%s;i++){%s x=%s(i),ip=0;%sBEGIN();%s r=%s(x,&ip);%s(x);printf(" =");%s(r);%s(ip);END();}'%(cnt,T,g,head,T,name,p,p,p)
        elif kind=='remquo':body='for(int i=0;i<N(%s);i++){%s x=%s(%s[i][0]),y=%s(%s[i][1]);int q=0;%sBEGIN();%s r=%s(x,y,&q);%s(x);%s(y);printf(" =");%s(r);printf(" %%d",q);END();}'%(two,T,g,two,g,two,head,T,name,p,p,p)
        elif kind=='sincos':body='for(int i=0;i<%s;i++){%s x=%s(i),s=0,co=0;%sBEGIN();%s(x,&s,&co);%s(x);printf(" =");%s(s);%s(co);END();}'%(cnt,T,g,head,name,p,p,p)
        elif kind=='lgamma_r':body='for(int i=0;i<%s;i++){%s x=%s(i);int s=0;%sBEGIN();%s r=%s(x,&s);%s(x);printf(" =");%s(r);printf(" %%d",s);END();}'%(cnt,T,g,head,T,name,p,p)
        elif kind=='jn':body='for(int i=0;i<%s;i+=2)for(int k=0;k<N(JN);k++){%s x=%s(i);%sBEGIN();%s r=%s(JN[k],x);printf(" %%d",JN[k]);%s(x);printf(" =");%s(r);END();}'%(cnt,T,g,head,T,name,p,p)
        elif kind=='ntw':body='for(int i=0;i<N(%s);i++){%s x=%s(%s[i][0]);long double y=gl(%s[i][1]);%sBEGIN();%s r=%s(x,y);%s(x);pl(y);printf(" =");%s(r);END();}'%(two,T,g,two,two,head,T,name,p,p)
        c.append(body)
    fenv=[n for n in ('feclearexcept','feraiseexcept','fetestexcept','fegetexceptflag','fesetexceptflag','fegetround','fesetround','fegetenv','fesetenv','feholdexcept','feupdateenv','fegetexcept','feenableexcept','fedisableexcept') if n in available]
    if len(fenv)==14:
        tests+=[(n,'fenv','-') for n in fenv]
        c.append('for(int e=0;e<64;e++){int ex=((e&1)?FE_INVALID:0)|((e&2)?FE_DIVBYZERO:0)|((e&4)?FE_OVERFLOW:0)|((e&8)?FE_UNDERFLOW:0)|((e&16)?FE_INEXACT:0)|((e&32)?FE_DENORMAL:0);'
                 'fexcept_t fl=0;fenv_t env,env2;memset(&env,0,sizeof env);memset(&env2,0,sizeof env2);int a1=feclearexcept(FE_ALL_EXCEPT),a2=feraiseexcept(ex),a3=fetestexcept(FE_ALL_EXCEPT),a4=fegetexceptflag(&fl,FE_ALL_EXCEPT);'
                 'int a5=feclearexcept(ex),a6=fetestexcept(FE_ALL_EXCEPT),a7=fesetexceptflag(&fl,ex),a8=fetestexcept(FE_ALL_EXCEPT),a9=fegetround(),a10=fegetenv(&env),a11=feholdexcept(&env2),a12=fetestexcept(FE_ALL_EXCEPT);'
                 'int a13=feraiseexcept(FE_INEXACT&ex),a14=feupdateenv(&env2),a15=fetestexcept(FE_ALL_EXCEPT),a16=fesetenv(&env),a17=fetestexcept(FE_ALL_EXCEPT),a18=fegetexcept(),a19=feenableexcept(0),a20=fedisableexcept(0);'
                 'printf("%d fenv %02x = %d %d %02x %d %d %02x %d %02x %d %d %d %02x %d %d %02x %d %02x %x %x %x %08x",m,ex,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,a16,a17,a18,a19,a20,(unsigned)fl);'
                 # fenv_t is the x87 environment (control, status, tag, then the last-instruction/operand
                 # pointers, which are code addresses and vary with ASLR) followed by MXCSR: print the
                 # deterministic words only.
                 'unsigned w[8];memcpy(w,&env,sizeof w<sizeof env?sizeof w:sizeof env);printf(" %08x %08x %08x %08x\\n",w[0],w[1],w[2],*(unsigned*)((char*)&env+sizeof env-4));fesetround(MODES[m]);}')
    c.append('}fesetround(FE_TONEAREST);return 0;}')
    return '\n'.join(c)+'\n',tests

def sweep_program(names):
    c=['#include <dlfcn.h>','#include <fenv.h>','#include <stdint.h>','#include <stdio.h>','#include <string.h>']
    for n in names:c.append('extern %s %s(%s);'%(('float',n,'float') if n.endswith('f') else ('double',n,'double')))
    c.append('int main(void){Dl_info info;if(!dladdr((void*)&%s,&info)||!info.dli_fname)return 2;printf("LIBM %%s\\n",info.dli_fname);if(fesetround(FE_TONEAREST))return 3;'%names[0])
    for n in names:
        if n.endswith('f'):
            c.append('{uint64_t h=1469598103934665603ULL;for(uint64_t i=0;i<(1ULL<<32);i+=16){uint32_t b=(uint32_t)i;float x,r;memcpy(&x,&b,4);r=%s(x);memcpy(&b,&r,4);h=(h^b)*1099511628211ULL;}printf("%s %%016llx\\n",(unsigned long long)h);}'%(n,n))
        else:
            c.append('{uint64_t h=1469598103934665603ULL,s=88172645463325252ULL;for(int i=0;i<(1<<24);i++){s^=s<<13;s^=s>>7;s^=s<<17;double x;uint64_t b=s;if(i&1)x=((double)(s>>11)*0x1p-53-0.5)*80.0;else memcpy(&x,&b,8);double r=%s(x);memcpy(&b,&r,8);h=(h^b)*1099511628211ULL;}printf("%s %%016llx\\n",(unsigned long long)h);}'%(n,n))
    c.append('return 0;}');return '\n'.join(c)+'\n'

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--libm-build',required=True,help='Output directory of bionic-libm-build.py (libm.so, report.json)')
    p.add_argument('--cache',required=True,help='Cache for the extracted, SHA-256 verified reference files (never uploaded)')
    p.add_argument('--work',help='Scratch directory; default: <libm-build>-compare-work')
    p.add_argument('--ndk');p.add_argument('--api',type=int,default=26);a=p.parse_args()
    built=Path(a.libm_build).resolve();cache=Path(a.cache).resolve();work=Path(a.work).resolve() if a.work else built.with_name(built.name+'-compare-work')
    require(not work.exists(),'Work directory exists: '+str(work));work.mkdir(parents=True)
    lock=json.loads(LOCK.read_text());allowed_doc=json.loads(ALLOWED.read_text()) if ALLOWED.exists() else {'differences':[]};allowed=allowed_doc['differences']
    out=built/'google-comparison.json';result={'passed':False,'reference':{k:lock[k] for k in ('package','url','sha1','sha256','files')},'lock_sha256':sha(LOCK)}
    def save():
        out.write_text(json.dumps(result,indent=2)+'\n')
        rp=built/'report.json'
        if rp.exists():
            r=json.loads(rp.read_text());r['google_comparison']={k:result.get(k) for k in ('passed','reference_source','ours_sha256','google_libm_sha256','symbols','functions_tested','cases','value_differences','flag_differences','unexplained_differences','nearest_mode_sweep','error')}
            r['google_comparison']['details']='google-comparison.json';rp.write_text(json.dumps(r,indent=2)+'\n')
    try:
        result['reference_source']=reference(cache,work/'fetch',lock)
        ours=built/'libm.so';require(ours.is_file(),'Source-built libm.so missing');result['ours_sha256']=sha(ours);result['google_libm_sha256']=sha(cache/'libm.so')
        ndk=build.ndk_root(a.ndk);tc=ndk/'toolchains/llvm/prebuilt/linux-x86_64';readelf=tc/'bin/llvm-readelf'
        dynsyms=lambda path:dynamic_symbols(readelf,path)
        gexp,gimp=dynsyms(cache/'libm.so');oexp,oimp=dynsyms(ours);cexp,_=dynsyms(cache/'libc.so')
        result['symbols']={'google_exported':len(gexp),'ours_exported':len(oexp),'only_google':sorted(set(gexp)-set(oexp)),'only_ours':sorted(set(oexp)-set(gexp)),
                           'version_mismatch':sorted(n for n in set(gexp)&set(oexp) if gexp[n]!=oexp[n]),'google_imports':sorted(gimp),'ours_imports':sorted(oimp)}
        source,tests=program(set(gexp)|({'ldexp'} if 'ldexp' in cexp else set()))
        (work/'libm-grid.c').write_text(source)
        exe=work/'libm-grid'
        build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%a.api,'-O1','-fno-builtin','-ffp-contract=off','-fPIE','-pie',work/'libm-grid.c','-o',exe,'-lm','-ldl'],log=work/'compile.log')
        result['functions_tested']=len(tests);result['test_functions']=[n for n,_,_ in tests]
        result['exports_not_called']=sorted(set(gexp)-{n for n,_,_ in tests})
        if 'ldexp' in [n for n,_,_ in tests]:result['note_ldexp']='ldexp (double) is exported by libc.so, not libm.so; it is identical in both runs'
        roots={}
        for label,libm in (('google',cache/'libm.so'),('ours',ours)):
            d=work/('run-'+label);d.mkdir();roots[label]=d
            for n in ('linker64','libc.so','libdl.so','libdl_android.so','ld-android.so'):shutil.copyfile(cache/n,d/n)
            shutil.copyfile(libm,d/'libm.so');(d/'linker64').chmod(0o755)
        def android_run(label,program,name,timeout=900):
            # Android's own linker64 and libc.so from the image; LD_LIBRARY_PATH selects the libm.so under test.
            d=roots[label];env={'LD_LIBRARY_PATH':str(d),'PATH':'/usr/bin:/bin'}
            r=subprocess.run([str(d/'linker64'),str(program)],env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=timeout)
            (work/('%s-%s.stderr'%(name,label))).write_bytes(r.stderr);require(r.returncode==0,'%s run failed (%d): %s'%(label,r.returncode,r.stderr.decode(errors='replace')[-2000:]))
            lines=r.stdout.decode().splitlines();require(lines and lines[0]=='LIBM '+str(d/'libm.so'),'%s run did not load the intended libm.so: %s'%(label,lines[:1]))
            (work/('%s-%s.txt'%(name,label))).write_text('\n'.join(lines[1:])+'\n');return lines[1:]
        outputs={label:android_run(label,exe,'grid') for label in roots}
        g,o=outputs['google'],outputs['ours'];require(len(g)==len(o),'Different number of result lines')
        stats={};values=[];flags=[]
        for lg,lo in zip(g,o):
            kg,_,rg=lg.partition(' = ');ko,_,ro=lo.partition(' = ');require(kg==ko,'Result lines out of step: %r %r'%(kg,ko))
            mode,name,inputs=(kg.split(' ',2)+[''])[:3];vg,_,fg=rg.partition(' | ');vo,_,fo=ro.partition(' | ')
            s=stats.setdefault(name,{'cases':0,'value_equal':0,'flags_equal':0});s['cases']+=1;s['value_equal']+=vg==vo;s['flags_equal']+=fg==fo
            case={'function':name,'rounding_mode':['nearest','upward','downward','towardzero'][int(mode)],'input':inputs,'google':vg,'ours':vo,'google_flags':fg,'ours_flags':fo}
            if vg!=vo:values.append(case)
            elif fg!=fo:flags.append(case)
        def ulps(c):
            # Largest distance in units in the last place over the printed floating-point results
            # (same width, same sign); None when flags, integers, signs or widths differ.
            if c['google_flags']!=c['ours_flags']:return None
            tg,to=c['google'].split(),c['ours'].split();worst=0
            if len(tg)!=len(to):return None
            for x,y in zip(tg,to):
                if x==y:continue
                if len(x)!=len(y) or len(x) not in (8,16,32):return None
                a,b=int(x,16),int(y,16);sign=1<<(len(x)*4-1)
                if (a&sign)!=(b&sign):return None
                worst=max(worst,abs(a-b))
            return worst
        def explained(c):
            u=ulps(c)
            return c['rounding_mode']!='nearest' and u is not None and any(x['function']==c['function'] and x['rounding_mode']==c['rounding_mode'] and u<=x['max_ulp'] for x in allowed)
        for c in values+flags:c['ulps']=ulps(c);c['explained']=explained(c)
        unexplained=[c for c in values+flags if not c['explained']]
        # Functions with recorded directed-rounding differences must stay bit-exact in round-to-nearest
        # well beyond the grid: a dense sweep (every 16th float bit pattern, 2^24 doubles), hashed.
        real={n for n,k,t in tests if k=='u' and t in 'df'}
        swept=sorted({x['function'] for x in allowed if x['function'] in real})
        if swept:
            sweep_src=work/'libm-sweep.c';sweep=work/'libm-sweep'
            sweep_src.write_text(sweep_program(swept));build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%a.api,'-O1','-fno-builtin','-fPIE','-pie',sweep_src,'-o',sweep,'-lm','-ldl'],log=work/'sweep-compile.log')
            hashes={label:android_run(label,sweep,'sweep',timeout=1800) for label in roots}
            result['nearest_mode_sweep']={'functions':swept,'float_inputs':1<<28,'double_inputs':1<<24,'google':hashes['google'],'ours':hashes['ours'],'equal':hashes['google']==hashes['ours']}
            require(hashes['google']==hashes['ours'],'Round-to-nearest sweep differs for '+', '.join(swept))
        result['allowed_explanation']=allowed_doc.get('explanation')
        result.update(cases=len(g),per_function=stats,value_differences=len(values),flag_differences=len(flags),
                      differences=values+flags,unexplained_differences=len(unexplained),
                      all_bit_exact=not values and not flags,
                      method='NDK %s test executable libm-grid run as linker64 <exe> with LD_LIBRARY_PATH holding Google\'s linker64, libc.so, libdl.so, libdl_android.so, ld-android.so and either libm.so; the first output line (dladdr of a libm function) proves which libm.so was loaded'%build.run([tc/'bin/clang','--version']).splitlines()[0])
        require(not unexplained,'%d unexplained differences between our libm.so and Google\'s'%len(unexplained))
        result['passed']=True
    except BaseException as e:result['error']=str(e)[-4000:];raise
    finally:save()
    print(json.dumps({k:result.get(k) for k in ('passed','functions_tested','cases','value_differences','flag_differences','unexplained_differences')}))
if __name__=='__main__':main()
