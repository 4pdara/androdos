"""Build the original bionic libm.so for x86_64 Android from pinned AOSP source.

The sources (bionic/libm, the Arm Optimized Routines math directory, the
Android.bp files and the Soong flag tables of android-16.0.0_r1) are fetched
and tree-verified by framework-native-sources.py with the `bionic-libm`
profile (art/framework/bionic-libm-inputs.lock.json).

Nothing about the module is hand-picked here.  bionic/libm/Android.bp and
external/arm-optimized-routines/Android.bp are parsed with a small Blueprint
parser, the `libm` cc_library (and its whole_static_libs) is resolved for the
android/x86_64/lib64 shared variant the same way Soong layers properties
(defaults, arch.x86_64, multilib.lib64, target.*, shared/static), and the
global Soong flag tables are read from the pinned build/soong Go sources.  The
few flags Soong adds implicitly in Go code are listed in IMPLICIT below; each
one is checked to occur literally in the pinned Soong file that adds it.

Compilation uses the official NDK clang ($ANDROID_HOME/ndk/<latest>) with
--target=x86_64-linux-android<api> and the NDK sysroot, links against the NDK
libc.so stub only, uses bionic's libm.map.txt converted by bionic's own
generate-version-script.py, and writes libm.so plus report.json.
"""
import argparse,concurrent.futures,hashlib,json,os,re,shutil,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/framework/bionic-libm-inputs.lock.json'
ARCH='x86_64'
# --arch arm64: the same modules for apps whose native libraries are arm64-v8a only
# (docs/ARM-TRANSLATION.md): Soong's generic arm64 device (arch variant armv8-a), its own pinned outputs.
ARCHES={
    'x86_64':{'triple':'x86_64-linux-android','soong':'x86_64','variant':'','machine':['-m64'],'elf':'X86-64','relocation':'R_X86_64_','runtime':'x86_64',
              'loader':['NONE','RELATIVE','64','GLOB_DAT','JUMP_SLOT']},
    'arm64':{'triple':'aarch64-linux-android','soong':'arm64','variant':'armv8-a','machine':[],'elf':'AArch64','relocation':'R_AARCH64_','runtime':'aarch64',
             'loader':['NONE','RELATIVE','ABS64','GLOB_DAT','JUMP_SLOT']},
    # --arch arm: for apps whose native libraries are armeabi-v7a only; Soong's second architecture (lib32, armv7-a-neon).
    'arm':{'triple':'armv7a-linux-androideabi','libdir':'arm-linux-androideabi','rust':'armv7-linux-androideabi','soong':'arm','variant':'armv7-a-neon','machine':[],
           'elf':'ARM','class':'ELF32','multilib':'lib32','relocation':'R_ARM_','runtime':'arm','loader':['NONE','RELATIVE','ABS32','GLOB_DAT','JUMP_SLOT']}}
def lib_layers():
    """Soong's property layers for the android/<arch> platform variant, in its order."""
    t=ARCHES[ARCH];lib=t.get('multilib','lib64');features=[('arch',ARCH,re.sub(r'\W','_',t['variant'])),('arch',ARCH,'neon')] if ARCH=='arm' else []
    return [('arch',ARCH)]+features+[('multilib',lib),('target','linux'),('target','bionic'),('target','android'),('target','not_windows'),('target','linux_'+ARCH),
            ('target','bionic_'+ARCH),('target','android_'+ARCH),('target','android'+lib[3:]),('target','platform')]
def layer_of(p,path):
    for key in path:p=p.get(key,{})
    return p or None
def instruction_set(mp,x):
    """32-bit ARM code is Thumb unless the module says otherwise (cc/compiler.go, InstructionSetFlags)."""
    if ARCH!='arm':return []
    isa=mp.get('instruction_set','thumb');require(isa in ('arm','thumb'),'Unknown instruction_set '+isa)
    return go_list(x,'armThumbCflags') if isa=='thumb' else []
def use_arch(name):
    """Selects the architecture for every step of this module; returns its table."""
    global ARCH,LOADER_RELOCATIONS
    ARCH=name;LOADER_RELOCATIONS={ARCHES[name]['relocation']+r for r in ARCHES[name]['loader']};return ARCHES[name]
def pinned_output(lock,key='output'):return lock[key if ARCH=='x86_64' else key+'_'+ARCH]
# Google's prebuilt x86_64 libm.so (android-16 system image), for comparison only.
EXPECTED={'exported_symbols':286,'imports':['__cxa_finalize','__stack_chk_fail','isnanf','ldexp','memset']}
LOADER_RELOCATIONS={'R_X86_64_NONE','R_X86_64_RELATIVE','R_X86_64_64','R_X86_64_GLOB_DAT','R_X86_64_JUMP_SLOT'}

# Flags Soong adds from Go code rather than from Android.bp or the flag tables.
# (flag, pinned Soong file that must contain the literal, why it applies to libm).
IMPLICIT_COMPILE=[
    ('-ftrivial-auto-var-init=zero','build/soong/cc/config/global.go','CommonGlobalCflags default (no AUTO_*_INITIALIZE env)'),
    ('-fPIC','build/soong/cc/library.go','libraries on non-Windows targets'),
    ('-DANDROID_STRICT','build/soong/cc/compiler.go','modules outside external/ only'),
    ('-fno-rtti','build/soong/cc/compiler.go','C++ sources without rtti: true'),
]
IMPLICIT_LINK=[
    ('-nostdlib','build/soong/cc/library.go','bionic shared library'),
    ('-Wl,--gc-sections','build/soong/cc/library.go','bionic shared library'),
    ('-shared','build/soong/cc/library.go','shared variant'),
    ('-Wl,-soname,','build/soong/cc/library.go','soname libm.so'),
    ('-Wl,--no-undefined','build/soong/cc/linker.go','allow_undefined_symbols unset'),
    ('-Wl,--pack-dyn-relocs=android+relr','build/soong/cc/linker.go','platform module (no sdk_version / min_sdk_version)'),
    ('-Wl,--version-script,','build/soong/cc/config/global.go','VersionScriptFlagPrefix'),
]

def require(value,message):
    if not value:raise RuntimeError(message)
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()

# ---------------------------------------------------------------- Blueprint
TOKEN=re.compile(r'\s+|//[^\n]*|/\*.*?\*/|(?P<str>"(?:[^"\\]|\\.)*")|(?P<int>-?\d+)|(?P<id>[A-Za-z_][A-Za-z0-9_]*)|(?P<op>\+=|[{}\[\]():,=+])',re.S)
def tokens(text):
    out=[];pos=0
    while pos<len(text):
        m=TOKEN.match(text,pos);require(m,'Blueprint syntax error at offset %d'%pos);pos=m.end()
        if m.group('str'):out.append(('str',json.loads(m.group('str'))))
        elif m.group('int'):out.append(('int',int(m.group('int'))))
        elif m.group('id'):out.append(('id',m.group('id')))
        elif m.group('op'):out.append(('op',m.group('op')))
    return out
def add(a,b):
    if isinstance(a,str) and isinstance(b,str):return a+b
    if isinstance(a,list) and isinstance(b,list):return a+b
    if isinstance(a,dict) and isinstance(b,dict):return merge(a,b)
    raise RuntimeError('Unsupported Blueprint + operands')
def parse_blueprint(text):
    """Return (variables, [(module_type, properties)]) for a Blueprint file."""
    t=tokens(text);i=0;variables={};modules=[]
    def peek(k=0):return t[i+k] if i+k<len(t) else (None,None)
    def take(kind=None,value=None):
        nonlocal i;tok=peek();require(tok[0] is not None,'Unexpected end of Blueprint')
        require((kind is None or tok[0]==kind) and (value is None or tok[1]==value),'Unexpected Blueprint token %r'%(tok,));i+=1;return tok[1]
    def props(close):
        d={}
        while peek()!=('op',close):
            key=take('id');require(peek()[1] in (':','='),'Expected property separator');take('op');d[key]=expr()
            if peek()==('op',','):take()
        take('op',close);return d
    def operand():
        kind,value=peek()
        if kind in ('str','int'):take();return value
        if kind=='id':
            take()
            if value in ('true','false'):return value=='true'
            require(value in variables,'Unknown Blueprint variable '+value);return variables[value]
        if value=='[':
            take();items=[]
            while peek()!=('op',']'):
                items.append(expr())
                if peek()==('op',','):take()
            take();return items
        if value=='{':take();return props('}')
        raise RuntimeError('Unsupported Blueprint expression %r'%(peek(),))
    def expr():
        value=operand()
        while peek()==('op','+'):take();value=add(value,operand())
        return value
    while i<len(t):
        name=take('id');op=peek()[1]
        if op in ('=','+='):
            take();value=expr();variables[name]=add(variables[name],value) if op=='+=' else value
        elif op=='{':take();modules.append((name,props('}')))
        elif op=='(':take();modules.append((name,props(')')))
        else:raise RuntimeError('Unexpected Blueprint statement at '+name)
    return variables,modules

def merge(base,extra):
    """Soong property merge: lists append, maps merge recursively, scalars are replaced."""
    out=dict(base)
    for key,value in extra.items():
        if key in out and isinstance(out[key],list) and isinstance(value,list):out[key]=out[key]+value
        elif key in out and isinstance(out[key],dict) and isinstance(value,dict):out[key]=merge(out[key],value)
        else:out[key]=value
    return out

class Blueprints:
    def __init__(self):self.modules={};self.unresolved_defaults=[]
    def load(self,path,module_dir):
        _,mods=parse_blueprint(Path(path).read_text())
        for kind,p in mods:
            # ndk_library "libm" is the NDK stub generator (Soong names it libm.ndk), not the implementation.
            if 'name' not in p or kind=='ndk_library':continue
            require(p['name'] not in self.modules,'Duplicate Blueprint module '+p['name']);self.modules[p['name']]=(kind,p,module_dir)
    def with_defaults(self,name,seen=()):
        kind,p,module_dir=self.modules[name];require(name not in seen,'Defaults cycle');out={}
        for d in p.get('defaults',[]):
            if d in self.modules:out=merge(out,self.with_defaults(d,seen+(name,)))
            else:self.unresolved_defaults.append({'module':name,'defaults':d})
        return merge(out,{k:v for k,v in p.items() if k!='defaults'})
    def resolve(self,name,variant):
        """Apply Soong's arch/target layering for android x86_64 (lib64, platform image)."""
        kind,_,module_dir=self.modules[name];p=self.with_defaults(name)
        layers=[('base',p)]
        for path in lib_layers():
            layer=layer_of(p,path)
            if layer is not None:layers.append(('.'.join(path),layer))
        out={};applied=[]
        for label,layer in layers:
            flat={k:v for k,v in layer.items() if k not in ('arch','multilib','target','shared','static','neon','armv7_a_neon')}
            out=merge(out,flat);applied.append(label)
            if variant in layer:out=merge(out,layer[variant]);applied.append(label+'.'+variant)
        srcs=[s for s in out.get('srcs',[]) if s not in set(out.get('exclude_srcs',[]))]
        return {'name':name,'module_type':kind,'module_dir':module_dir,'variant':variant,'applied_layers':applied,
                'srcs':srcs,'excluded_srcs':out.get('exclude_srcs',[]),'properties':{k:v for k,v in out.items() if k not in ('srcs','exclude_srcs')}}

# ---------------------------------------------------------------- Soong Go flag tables
def go_list(text,name):
    one=re.search(r'\b'+re.escape(name)+r'\s*=\s*\[\]string\{([^\n]*)\}\n',text)  # on one line
    if one:return re.findall(r'"((?:[^"\\]|\\.)*)"',one.group(1))
    m=re.search(r'\b'+re.escape(name)+r'\s*=\s*\[\]string\{(.*?)\n\t\}',text,re.S);require(m,'Missing Soong flag table '+name)
    body=re.sub(r'//[^\n]*','',m.group(1));return re.findall(r'"((?:[^"\\]|\\.)*)"',body)
def go_map_entry(text,name,key):
    m=re.search(r'\b'+re.escape(name)+r'\s*=\s*map\[string\]\[\]string\{(.*?)\n\t\}',text,re.S);require(m,'Missing Soong map '+name)
    e=re.search(r'"'+re.escape(key)+r'"\s*:\s*\[\]string\{(.*?)\}',m.group(1),re.S);require(e,'Missing Soong map entry')
    return re.findall(r'"((?:[^"\\]|\\.)*)"',e.group(1))

def ndk_root(explicit,revision=None):
    if explicit:return Path(explicit)
    base=Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or '/usr/local/lib/android/sdk')/'ndk'
    if revision:
        pinned=base/revision;require((pinned/'toolchains/llvm/prebuilt/linux-x86_64/bin/clang').exists(),'The pinned NDK %s is required under %s'%(revision,base))
        return pinned
    found=[]
    for d in base.glob('*'):
        if re.fullmatch(r'\d+(\.\d+)*',d.name) and (d/'toolchains/llvm/prebuilt/linux-x86_64/bin/clang').exists():
            found.append((tuple(int(x) for x in d.name.split('.')),d))
    require(found,'An official Android NDK is required under '+str(base))
    return max(found)[1]

def run(argv,log=None,cwd=None):
    r=subprocess.run([str(a) for a in argv],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,cwd=cwd)
    if log:Path(log).write_text(r.stdout)
    if r.returncode:raise RuntimeError('Command failed (%d): %s\n%s'%(r.returncode,' '.join(map(str,argv)),r.stdout[-6000:]))
    return r.stdout

# ---------------------------------------------------------------- shared steps (libm, libz)
def fetch_sources(profile,cache,work,lock_path):
    """Pinned sources through framework-native-sources.py, verified by tree hash before anything reads them."""
    run([sys.executable,ROOT/'scripts/framework-native-sources.py','--profile',profile,'--cache',cache,'--output',work/'sources'])
    sources_report=json.loads((work/'sources/report.json').read_text());require(sources_report['verified'],'Pinned sources were not verified')
    lock=json.loads(Path(lock_path).read_text())
    inputs={'tag':lock['tag'],'archives':[{k:x[k] for k in ('project','commit','subdirectory','url','tree_sha256','observed_archive_sha256')} for x in lock['archives']],
            'received_archives':sources_report['archives'],
            'files':[{k:x[k] for k in ('project','commit','file','sha256')} for x in lock['files']],'verified_files':sources_report['files']}
    return work/'sources/source',lock,inputs

# Debug-info only flags are irrelevant without -g; the output is stripped like Soong's installed copy.
DEBUG_ONLY={'-fdebug-default-version=5','-gsimple-template-names','-gz=zstd','-fcolor-diagnostics'}
def soong_flags(src,implicit,debug=False):
    """The global Soong flag tables from the pinned Go sources, for a device x86_64 module; each implicit
    flag must occur literally in the pinned Soong file that adds it.  debug keeps the debug-info flags and
    Soong's default -g (CommonGlobalCflags, CLANG_DEFAULT_DEBUG_LEVEL unset), for modules whose code
    generation depends on debug info (afdo's flow-sensitive discriminators)."""
    g=(src/'build/soong/cc/config/global.go').read_text();t=ARCHES[ARCH];x=(src/('build/soong/cc/config/%s_device.go'%t['soong'])).read_text()
    for flag,where,_ in implicit:require('"'+flag in (src/where).read_text(),'Implicit Soong flag not found in pinned source: '+flag)
    f={'cstd':re.search(r'CStdVersion\s*=\s*"([^"]+)"',g).group(1),'cppstd':re.search(r'CppStdVersion\s*=\s*"([^"]+)"',g).group(1),
       'common':[v for v in go_list(g,'commonGlobalCflags') if debug or v not in DEBUG_ONLY]+['-ftrivial-auto-var-init=zero']+(['-g'] if debug else []),
       'device':go_list(g,'deviceGlobalCflags'),'x64':go_list(x,t['soong']+'Cflags')+['-D__BIONIC_DEPRECATED_PAGE_SIZE_MACRO'],
       'arch_variant':(go_list(x,'armToolchainCflags') if ARCH=='arm' else [])+go_map_entry(x,t['soong']+'ArchVariantCflags',t['variant']),'no_override':go_list(g,'noOverrideGlobalCflags'),
       'external':go_list(g,'extraExternalCflags'),'no_override_external':go_list(g,'noOverrideExternalGlobalCflags')}
    f['device_go']=x
    ld=go_list(g,'deviceGlobalLdflags')+go_list(g,'commonGlobalLldflags')+go_list(x,t['soong']+'Ldflags')+(go_list(x,'armFixCortexA8LdFlags') if ARCH=='arm' else [])+['-Wl,-z,max-page-size=4096']
    f['ld_global']=[v for v in ld if v!='-fuse-ld=lld']+['-fuse-ld=lld'];f['debug']=debug
    return f
SOONG_FLAGS_NOTE={'source':'build/soong cc/config/global.go and x86_64_device.go (pinned)','omitted_debug_only':sorted(DEBUG_ONLY),
                  'ndk_substitutions':['--sysroot NDK headers replace -nostdlibinc + bionic/libc/include (header_libs libc_headers)',
                                       '-nostdinc++ for stl: none (Soong uses -nostdlibinc)','-Wno-unknown-warning-option for flags newer than the NDK clang',
                                       '-Wl,-z,max-page-size=4096 is Soong\'s default PRODUCT_MAX_PAGE_SIZE_SUPPORTED']}

def ndk_toolchain(explicit,lock,api,compile_api=None):
    """The pinned official NDK: clang for x86_64-linux-android<api>, its sysroot and compiler-rt builtins.
    compile_api, when given, is the API level of the compiler's target triple (Soong compiles platform
    modules for android10000, the future API level); api picks the NDK stubs and crt objects."""
    ndk=ndk_root(explicit,lock['toolchain']['ndk_revision']);bins=ndk/'toolchains/llvm/prebuilt/linux-x86_64';sysroot=bins/'sysroot'
    tc={'ndk':ndk,'clang':bins/'bin/clang','clangxx':bins/'bin/clang++','sysroot':sysroot,'libdir':sysroot/'usr/lib'/ARCHES[ARCH].get('libdir',ARCHES[ARCH]['triple'])/str(api),
        'readelf':bins/'bin/llvm-readelf','strip':bins/'bin/llvm-strip','target':'--target=%s%d'%(ARCHES[ARCH]['triple'],api)}
    tc['compile_target']='--target=%s%d'%(ARCHES[ARCH]['triple'],compile_api or api)
    require(tc['libdir'].is_dir(),'NDK lacks API %d libraries'%api)
    props=(ndk/'source.properties').read_text() if (ndk/'source.properties').exists() else ''
    tc['builtins']=Path(run([tc['clang'],tc['target'],'--rtlib=compiler-rt','-print-libgcc-file-name']).strip());require(tc['builtins'].is_file(),'compiler-rt builtins missing')
    tc['report']={'ndk':str(ndk),'ndk_revision':(re.search(r'Pkg.Revision\s*=\s*(\S+)',props) or [None,None])[1],
                  'clang':str(tc['clang']),'clang_version':run([tc['clang'],'--version']).splitlines()[0],'sysroot':str(sysroot)}
    require(tc['report']['ndk_revision']==lock['toolchain']['ndk_revision'],'NDK %s is not the pinned %s'%(tc['report']['ndk_revision'],lock['toolchain']['ndk_revision']))
    return tc

def exported_builtins(tc,work):
    """libclang_rt.builtins-exported, a prebuilt of the platform's clang: the NDK's builtins with default visibility
    (32-bit ARM's libc and libm export some of them through their version scripts)."""
    bins=Path(tc['clang']).parent;(work/'archives').mkdir(exist_ok=True);exported=work/'archives/libclang_rt.builtins-exported.a'
    names=sorted({l.split()[7] for l in run([tc['readelf'],'-s','-W',tc['builtins']]).splitlines()
                  if len(l.split())>=8 and l.split()[4] in ('GLOBAL','WEAK') and l.split()[5]=='HIDDEN' and l.split()[6]!='UND'})
    (work/'builtins-visibility.txt').write_text('\n'.join(names)+'\n')
    run([bins/'llvm-objcopy','--set-symbols-visibility=%s=default'%(work/'builtins-visibility.txt'),tc['builtins'],exported]);return exported

def compile_modules(resolved,src,work,f,tc,jobs_count,local_cflags=()):
    """Compiles every source of the resolved modules as Soong would: global flags, include dirs, the
    module's local flags (local_cflags first: Soong prepends the ones it adds from Go code), the
    language standard, then the no-override flags. Returns (objects, module entries, commands)."""
    # Soong compiles platform code with -nostdlibinc and bionic's own headers; with the NDK the sysroot
    # supplies those libc headers, and -nostdinc++ keeps libc++ out exactly like stl: "none".
    toolchain=[tc['compile_target'],'--sysroot='+str(tc['sysroot'])]+ARCHES[ARCH]['machine']+f['arch_variant']+f['x64']
    objects=[];jobs=[];modules=[]
    for m in resolved:
        mp=m['properties'];mdir=src/m['module_dir'];third_party=m['module_dir'].startswith('external/')
        includes=['-I'+str(mdir/d) for d in mp.get('local_include_dirs',[])]
        for d in mp.get('include_dirs',[]):
            # bionic/libc is listed for libm; nothing in libm includes from it beyond the public libc
            # headers, which come from the NDK sysroot (only Android.bp is pinned from bionic/libc).
            includes.append('-I'+str(src/d))
        includes.append('-I'+str(mdir))
        global_flags=toolchain+f['common']+f['device']+(f['external'] if third_party else [])+['-fPIC']+([] if third_party else ['-DANDROID_STRICT'])+instruction_set(mp,f['device_go'])
        # With debug info, paths relative to the source tree as in Soong (which compiles from the tree
        # root and maps /proc/self/cwd away): the build ID covers the debug info, so the output must
        # not depend on where the sources or the NDK are.
        if f['debug']:global_flags=global_flags+['-fdebug-compilation-dir=.','-ffile-prefix-map=%s/='%src,'-ffile-prefix-map=%s/=ndk/'%tc['ndk']]
        module_cflags=[]
        for c in mp.get('cflags',[]):module_cflags+=c.split(' ',1) if c.startswith('-include ') else [c]
        tail=f['no_override']+(f['no_override_external'] if third_party else [])+['-Wno-unknown-warning-option']
        modules.append({'module':m['name'],'module_dir':m['module_dir'],'applied_layers':m['applied_layers'],'sources':len(m['srcs']),
               'excluded_srcs':m['excluded_srcs'],'cflags':mp.get('cflags',[]),'local_include_dirs':mp.get('local_include_dirs',[]),
               'include_dirs':mp.get('include_dirs',[]),'ldflags':mp.get('ldflags',[]),'whole_static_libs':mp.get('whole_static_libs',[]),
               'header_libs':mp.get('header_libs',[]),'system_shared_libs':mp.get('system_shared_libs'),'stl':mp.get('stl'),'version_script':mp.get('version_script')})
        for s in m['srcs']:
            path=mdir/s;require(path.is_file(),'Missing Android.bp source '+s)
            cxx=path.suffix in ('.cpp','.cc')
            lang=['-std='+f['cppstd'],'-fno-rtti','-nostdinc++'] if cxx else ['-std='+f['cstd']]
            obj=work/'objects'/m['module_dir']/(s+'.o');obj.parent.mkdir(parents=True,exist_ok=True)
            jobs.append([tc['clangxx'] if cxx else tc['clang']]+global_flags+includes+list(local_cflags)+module_cflags+lang+tail+['-c',path,'-o',obj]);objects.append(obj)
    def compile_one(argv):
        obj=Path(argv[-1]);run(argv,log=str(obj)+'.log');return obj
    with concurrent.futures.ThreadPoolExecutor(max(1,jobs_count)) as pool:list(pool.map(compile_one,jobs))
    return objects,modules,[[str(v) for v in j] for j in jobs]

def inspect_library(final,readelf,out):
    """The dynamic view of a linked library (readelf.txt beside it): SONAME, DT_NEEDED, dynamic tags,
    exports with their version nodes, imports and relocation types."""
    dyn=run([readelf,'--dynamic','-W',final]);syms=run([readelf,'--dyn-syms','-W',final]);relocs=run([readelf,'--relocs','-W',final])
    hdr=run([readelf,'--file-header','-W',final]);(out/'readelf.txt').write_text(hdr+dyn+syms+relocs)
    require(ARCHES[ARCH]['elf'] in hdr and ARCHES[ARCH].get('class','ELF64') in hdr and 'DYN' in hdr,'Unexpected ELF header')
    tags=sorted(set(re.findall(r'^\s*0x[0-9a-f]+\s+\(([A-Za-z0-9_]+)\)',dyn,re.M)))
    exported=set();imported=set();versions={}
    for line in syms.splitlines():
        f=line.split()
        if len(f)<8 or not f[0].rstrip(':').isdigit() or f[4] not in ('GLOBAL','WEAK'):continue
        name=f[7];base=name.split('@')[0]
        if f[6]=='UND':imported.add(base)
        else:exported.add(base);versions[base]=name[len(base):].lstrip('@')
    types=set(re.findall(r'\b('+ARCHES[ARCH]['relocation']+r'[A-Z0-9_]+)\b',relocs))
    relr='RELR' in tags or 'ANDROID_RELR' in tags or 'RELRSZ' in tags or '.relr.dyn' in relocs
    if relr:types.add(ARCHES[ARCH]['relocation']+'RELATIVE')  # RELR encodes only relative relocations
    types=sorted(types)
    require('TEXTREL' not in tags,'Text relocations present')
    return {'needed':re.findall(r'\(NEEDED\)\s+Shared library: \[([^\]]+)\]',dyn),'soname':re.findall(r'\(SONAME\)\s+Library soname: \[([^\]]+)\]',dyn),
            'tags':tags,'exported':exported,'imported':imported,'versions':versions,'types':types,'relr':relr,
            'aps2':any(t in tags for t in ('ANDROID_RELA','ANDROID_RELASZ','ANDROID_REL','ANDROID_RELSZ')),'unsupported':[t for t in types if t not in LOADER_RELOCATIONS]}

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--output',required=True);p.add_argument('--cache',required=True)
    p.add_argument('--ndk',help='NDK root; default: the pinned revision (lock toolchain.ndk_revision) under $ANDROID_HOME/ndk')
    p.add_argument('--api',type=int,default=26,help='Minimum API level (LIBC_O, introduced=26, is the newest libm version node)')
    p.add_argument('--work',help='Scratch directory for sources and objects; default: <output>-work')
    p.add_argument('--arch',choices=sorted(ARCHES),default='x86_64')
    p.add_argument('--jobs',type=int,default=os.cpu_count() or 2);a=p.parse_args();use_arch(a.arch)
    out=Path(a.output).resolve();require(not out.exists() or not any(out.iterdir()),'Output directory must be empty');out.mkdir(parents=True,exist_ok=True)
    work=Path(a.work).resolve() if a.work else out.with_name(out.name+'-work');require(not work.exists(),'Work directory exists: '+str(work))
    report={'built':False,'lock':str(LOCK.relative_to(ROOT)),'lock_sha256':sha(LOCK),'target':'%s%d'%(ARCHES[ARCH]['triple'],a.api)}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    try:
        # 1. Pinned sources, verified by tree hash before anything reads them.
        src,lock,report['inputs']=fetch_sources('bionic-libm',a.cache,work,LOCK)

        # 2. Blueprint: resolve libm and its whole_static_libs.
        bp=Blueprints();bp.load(src/'bionic/libm/Android.bp','bionic/libm');bp.load(src/'external/arm-optimized-routines/Android.bp','external/arm-optimized-routines')
        bp.load(src/'bionic/libc/Android.bp','bionic/libc')
        libm=bp.resolve('libm','shared');lp=libm['properties']
        require(bp.modules['libm'][0]=='cc_library','libm is not a cc_library')
        statics=[bp.resolve(n,'static') for n in lp.get('whole_static_libs',[])]
        for s in statics:require(s['module_type']=='cc_library_static','Unexpected whole_static_libs module type')
        builtins_exported=['libclang_rt.builtins-exported'] if ARCH=='arm' else []  # some 32-bit ARM builtins are part of libm's interface
        require(lp.get('static_libs',[])==builtins_exported and not lp.get('shared_libs'),'Unexpected extra libraries for x86_64 libm')
        require(lp.get('system_shared_libs')==['libc'] and lp.get('stl')=='none','Unexpected libm runtime dependencies')
        for d in bp.unresolved_defaults:
            require(d['defaults']=='linux_bionic_supported','Unresolved Blueprint defaults '+d['defaults'])
            d['reason']='Defined in build/soong; only enables the host linux_bionic OS, not android_x86_64'

        # 3. Version script through bionic's own generator (genrule libm.x86_64.map).
        vs=lp.get('version_script','');require(vs.startswith(':'),'Expected a genrule version script')
        kind,gen,_=bp.modules[vs[1:]];require(kind=='genrule' and gen['tools']==['generate-version-script'],'Unexpected version script rule')
        cmd=gen['cmd'].split();require(cmd[0]=='$(location' and cmd[1]=='generate-version-script)' and cmd[3:]==['$(in)','$(out)'],'Unexpected genrule command')
        version_script=work/gen['out'][0]
        run([sys.executable,'-I',src/'bionic/tools/generate-version-script.py',cmd[2],src/'bionic/libm'/gen['srcs'][0],version_script])
        map_symbols=re.findall(r'^\s*([A-Za-z_][A-Za-z0-9_]*);',version_script.read_text(),re.M)

        # 4. Soong flags from the pinned Go tables, then compilation with the pinned NDK.
        f=soong_flags(src,IMPLICIT_COMPILE+IMPLICIT_LINK)
        tc=ndk_toolchain(a.ndk,lock,a.api);report['compiler']=tc['report']
        report['blueprint']={'files':['bionic/libm/Android.bp','external/arm-optimized-routines/Android.bp','bionic/libc/Android.bp'],
                             'modules':None,'unresolved_defaults':bp.unresolved_defaults,
                             'version_script':{'genrule':vs[1:],'generator':'bionic/tools/generate-version-script.py','arch':cmd[2],'symbols':len(map_symbols)}}
        report['soong_flags']=dict(SOONG_FLAGS_NOTE,implicit=[{'flag':x,'pinned_source':w,'reason':r} for x,w,r in IMPLICIT_COMPILE+IMPLICIT_LINK])
        objects,report['blueprint']['modules'],report['compile_commands']=compile_modules([libm]+statics,src,work,f,tc,a.jobs)

        # 5. Link: crtbegin_so/crtend_so + objects + compiler-rt builtins + NDK libc.so stub only.
        lib=work/'libm.so.unstripped';libdir=tc['libdir'];builtins=tc['builtins']
        link=[tc['clang'],tc['target'],'--sysroot='+str(tc['sysroot'])]+f['ld_global']+['-nostdlib','-Wl,--gc-sections','-shared','-Wl,-soname,libm.so','-Wl,--no-undefined',
              '-Wl,--pack-dyn-relocs=android+relr','-Wl,--exclude-libs,'+builtins.name]+lp.get('ldflags',[])+['-Wl,--version-script,'+str(version_script),
              libdir/'crtbegin_so.o']+objects+([exported_builtins(tc,work)] if ARCH=='arm' else [])+[builtins,libdir/'libc.so',libdir/'crtend_so.o','-o',lib]
        run(link,log=work/'link.log');report['link_command']=[str(v) for v in link]
        final=out/'libm.so';run([tc['strip'],'--strip-all','-o',final,lib]);report['strip_command']=[str(tc['strip']),'--strip-all']

        # 6. Inspect the result.
        d=inspect_library(final,tc['readelf'],out);exported=d['exported'];imported=d['imported']
        require(d['soname']==['libm.so'] and d['needed']==['libc.so'],'Unexpected SONAME/DT_NEEDED')
        report.update(output={'file':'libm.so','bytes':final.stat().st_size,'sha256':sha(final),'unstripped_sha256':sha(lib)},
                      soname=d['soname'][0],dt_needed=d['needed'],dynamic_tags=d['tags'],exported_symbol_count=len(exported),
                      exported_versions=sorted(set(d['versions'].values())),imported_symbols=sorted(imported),
                      relocation_types=d['types'],relr_present=d['relr'],android_aps2_present=d['aps2'],relocation_types_unsupported_by_loader=d['unsupported'],
                      comparison={'google_prebuilt':EXPECTED,'exported_count_delta':len(exported)-EXPECTED['exported_symbols'],
                                  'imports_missing_vs_google':sorted(set(EXPECTED['imports'])-imported),'imports_extra_vs_google':sorted(imported-set(EXPECTED['imports'])),
                                  'version_script_symbols_not_exported':sorted(set(map_symbols)-exported),'exported_not_in_version_script':sorted(exported-set(map_symbols)),
                                  'notes':(['__cxa_atexit and __register_atfork come from this NDK\'s crtbegin_so.o: its hidden atexit/pthread_atfork helpers share one .text section with __on_dlclose, so --gc-sections cannot drop them (NDK r30\'s crtbegin_so.o does not have this problem).'] if {'__cxa_atexit','__register_atfork'}&imported else [])+
                                          ['memset is emitted by -ftrivial-auto-var-init=zero (Soong default), as in the prebuilt.']})
        # 7. License texts travel with the binary.
        lic=out/'licenses';lic.mkdir()
        for name,path in (('bionic-libm-NOTICE','bionic/libm/NOTICE'),('arm-optimized-routines-LICENSE','external/arm-optimized-routines/LICENSE')):
            shutil.copyfile(src/path,lic/name)
        report['licenses']=[dict(x,file='licenses/'+n,sha256=sha(lic/n)) for x,n in zip(lock['licenses'],('bionic-libm-NOTICE','arm-optimized-routines-LICENSE'))]
        # The pinned output: a deliberate change of source, flags or NDK updates it.
        report['output_pinned']={k:report['output'][k] for k in ('sha256','bytes')}=={k:pinned_output(lock)[k] for k in ('sha256','bytes')}
        require(report['output_pinned'],'libm.so %s is not the pinned %s'%(report['output'],pinned_output(lock)))
        report['built']=True
    except BaseException as e:report['error']=str(e)[-8000:];raise
    finally:save()
    print(json.dumps({k:report.get(k) for k in ('built','exported_symbol_count','imported_symbols','dt_needed','relocation_types','relocation_types_unsupported_by_loader')}|{'sha256':report.get('output',{}).get('sha256')}))
if __name__=='__main__':main()
