"""Build the original bionic libc.so, libdl.so and libstdc++.so for x86_64 Android from pinned AOSP source.

A4 (art/windows/NDK-HOST.md, "Original libc.so"): the sources (bionic/libc,
bionic/libdl, bionic/linker's ld_android.cpp, external/scudo, gwp_asan,
llvm-libc, the property info parser, the liblog and libcutils headers, the
Rust crates of bionic's ICU4X wrapper, the Android.bp files and the Soong flag
tables of android-16.0.0_r1) are fetched and tree-verified by
framework-native-sources.py with the `bionic-libc` profile
(art/framework/bionic-libc-inputs.lock.json).

Nothing about the modules is hand-picked.  Every Android.bp is parsed with a
small Blueprint parser (select() on release flags evaluates the pinned flag
declaration's default, as the AOSP release configurations of android-16 set
no other value), modules are resolved for the android/x86_64/lib64 platform
APEX variant the way Soong layers properties (defaults, arch.x86_64,
multilib.lib64, target.*, shared/static, product_variables.platform_sdk_version),
and each module's sources are compiled with Soong's flag composition
(cc/builder.go: global common, C/C++/assembler, local, system include and
no-override flags; cc/compiler.go: -nostdlibinc, include directories, the
APEX define, -DANDROID_STRICT outside external/).  The global tables come
from the pinned build/soong Go sources.  libc's whole_static_libs (and
theirs) are linked whole, static_libs (libdl_android, the compiler runtime)
as archives, shared_libs (ld-android, libdl) as the libraries built here.

Substitutions, each recorded in report.json: the official NDK's clang (the
pinned revision) instead of the platform clang; the NDK's compiler-rt
builtins and its x86_64 libunwind.a instead of the platform clang prebuilts'
(libunwind-exported is a prebuilt of LLVM's libunwind there too); the Rust
toolchain is the upstream release Soong pins by version (RustDefaultVersion)
with its x86_64-linux-android standard library, run with RUSTC_BOOTSTRAP=1
for Soong's -Z flags.  Debug information is not generated (libc keeps its
symbol table, as Soong's keep_symbols strip does, but no DWARF).

Also built, with the same machinery: ld-android.so from bionic/linker (the
original link stub libc.so and libdl.so are linked against; never shipped:
at run time the AndroDos loader provides these entry points), and the AndroDos
loader glue art/windows/bionic/androdos_ld.cpp, compiled against the same
bionic private headers so its view of libc_shared_globals, pthread_internal_t,
bionic_tcb and bionic_tls is libc's own.
"""
import argparse,concurrent.futures,fnmatch,hashlib,importlib.util,json,os,re,shutil,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/framework/bionic-libc-inputs.lock.json'
spec=importlib.util.spec_from_file_location('bionic_libm_build',ROOT/'scripts/bionic-libm-build.py')
build=importlib.util.module_from_spec(spec);spec.loader.exec_module(build)
require=build.require;sha=build.sha;run=build.run
ARCH='x86_64';PLATFORM_SDK=36;FUTURE_API=10000

# Google's prebuilt x86_64 libc.so/libdl.so (android-16 system image, runtime APEX): for the report;
# scripts/bionic-libc-compare.py compares with the files themselves (CI only, never shipped).
GOOGLE={'libc.so':{'dt_needed':['ld-android.so','libdl.so'],'exported_symbols':1471,
                   'imports':['__loader_add_thread_local_dtor','__loader_android_get_exported_namespace','__loader_remove_thread_local_dtor',
                              '__loader_shared_globals','__scudo_default_options','android_dlopen_ext','android_get_application_target_sdk_version',
                              'dl_iterate_phdr','dladdr','dlclose','dlerror','dlopen','dlsym']},
        'libdl.so':{'dt_needed':['ld-android.so'],'exported_symbols':14},
        'libstdc++.so':{'dt_needed':['libc.so'],'exported_symbols':13}}
# Modules that are prebuilts of the platform clang (prebuilts/clang/host/linux-x86/Android.bp), outside
# the pinned source tree: the NDK's build of the same component stands in (report.json substitutions).
PREBUILT_SUBSTITUTES={'libunwind-exported':'the NDK\'s LLVM libunwind.a for x86_64 Android (default visibility, as libunwind-exported)',
                      'libclang_rt.builtins-exported':'the NDK\'s compiler-rt builtins, for 32-bit ARM only (default visibility: libc.so exports the __aeabi_* functions)'}
# Warnings the NDK's clang 21 adds over the platform's clang 20 (r547379), which the pinned sources
# predate; -Werror would otherwise turn them into errors. They change no code.
NEWER_WARNINGS=['-Wno-unterminated-string-initialization']
LOADER_TLS_IFUNC={'x86_64':['TPOFF64','IRELATIVE'],'arm64':['TLS_TPREL64','IRELATIVE'],'arm':['TLS_TPOFF32','IRELATIVE']}  # besides build.LOADER_RELOCATIONS

# ---------------------------------------------------------------- Blueprint (with select())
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
def parse_blueprint(text,release_flags,selects):
    """(variables, [(module_type, properties)]); select(release_flag("F"), {...}) takes the branch of
    the flag's value (release_flags) or `default`, and is recorded in `selects`."""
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
    def select():
        take('op','(');kind=take('id');take('op','(');flag=take('str');take('op',')');take('op',',');take('op','{')
        require(kind=='release_flag','Unsupported select() condition '+kind);require(flag in release_flags,'Release flag not pinned: '+flag)
        branches={}
        while peek()!=('op','}'):
            k=take();take('op',':');branches[k]=expr()
            if peek()==('op',','):take()
        take('op','}');take('op',')')
        value=release_flags[flag];key='true' if value is True else 'false' if value is False else value
        chosen=branches[key] if key in branches else branches['default']
        selects.append({'flag':flag,'value':value,'branch':key if key in branches else 'default'});return chosen
    def operand():
        kind,value=peek()
        if kind in ('str','int'):take();return value
        if kind=='id':
            take()
            if value in ('true','false'):return value=='true'
            if value=='select' and peek()==('op','('):return select()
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
        while peek()==('op','+'):take();value=build.add(value,operand())
        return value
    while i<len(t):
        name=take('id');op=peek()[1]
        if op in ('=','+='):
            take();value=expr();variables[name]=build.add(variables[name],value) if op=='+=' else value
        elif op=='{':take();modules.append((name,props('}')))
        elif op=='(':take();modules.append((name,props(')')))
        else:raise RuntimeError('Unexpected Blueprint statement at '+name)
    return variables,modules
merge=build.merge
# Module types that only describe stubs, headers for the NDK, tests or packaging.
IGNORED_KINDS={'ndk_library','ndk_headers','license','package','cc_test','cc_test_host','cc_benchmark','cc_fuzz','cc_genrule',
               'cc_library_host_static','cc_binary','cc_binary_host','rust_test','rust_test_host','rust_bindgen','rust_ffi',
               'cc_rustlibs_for_make','cc_prebuilt_library_static','llvm_prebuilt_library_static','sh_binary_host','python_binary_host',
               'cc_defaults_host','java_library','prebuilt_etc','rust_fuzz','rust_benchmark','cc_library_host_shared','rust_library_rlib',
               'rust_ffi_shared','rust_ffi_host_static','cc_test_library','toolchain_library','dirgroup','cc_baremetal_defaults'}
SKIP_LAYER_KEYS=('arch','multilib','target','shared','static','product_variables','neon','armv7_a_neon')

class Tree:
    def __init__(self,src,release_flags):
        self.src=src;self.release_flags=release_flags;self.modules={};self.unresolved_defaults=[];self.selects=[];self.files=[]
    def load(self,rel):
        path=self.src/rel;module_dir=str(Path(rel).parent);self.files.append(rel)
        _,mods=parse_blueprint(path.read_text(),self.release_flags,self.selects)
        for kind,p in mods:
            if 'name' not in p or kind in IGNORED_KINDS:continue
            require(p['name'] not in self.modules,'Duplicate Blueprint module '+p['name']);self.modules[p['name']]=(kind,p,module_dir)
    def kind(self,name):return self.modules[name][0]
    def with_defaults(self,name,seen=()):
        kind,p,module_dir=self.modules[name];require(name not in seen,'Defaults cycle');out={}
        for d in p.get('defaults',[]):
            if d in self.modules:out=merge(out,self.with_defaults(d,seen+(name,)))
            elif {'module':name,'defaults':d} not in self.unresolved_defaults:self.unresolved_defaults.append({'module':name,'defaults':d})
        return merge(out,{k:v for k,v in p.items() if k!='defaults'})
    def resolve(self,name,variant):
        """Soong's layering for the android x86_64 (lib64, platform) variant; variant is shared or static."""
        require(name in self.modules,'Unknown Blueprint module '+name)
        kind,_,module_dir=self.modules[name];p=self.with_defaults(name)
        layers=[('base',p)]
        for path in build.lib_layers():
            layer=build.layer_of(p,path)
            if layer is not None:layers.append(('.'.join(path),layer))
        # product_variables: platform_sdk_version is always set (its %d is the SDK level); the
        # malloc_* and debuggable variables are unset in the platform's default product configuration.
        pv=p.get('product_variables',{}).get('platform_sdk_version')
        if pv is not None:
            layers.append(('product_variables.platform_sdk_version',{k:[x.replace('%d',str(PLATFORM_SDK)) for x in v] if isinstance(v,list) else v for k,v in pv.items()}))
        out={};applied=[]
        for label,layer in layers:
            flat={k:v for k,v in layer.items() if k not in SKIP_LAYER_KEYS}
            out=merge(out,flat);applied.append(label)
            if variant in layer:out=merge(out,layer[variant]);applied.append(label+'.'+variant)
        return {'name':name,'module_type':kind,'module_dir':module_dir,'variant':variant,'applied_layers':applied,'properties':out}
    def sources(self,m,key='srcs'):
        """Expanded sources (globs, :filegroups, :genrules) as (path, generated) pairs."""
        mp=m['properties'];base=self.src/m['module_dir'];out=[]
        excludes=set()
        for e in mp.get('exclude_srcs',[]):excludes.update(str(p) for p in self.expand(base,e))
        for s in mp.get(key,[]):
            if s.startswith(':'):
                kind,fg,fdir=self.modules[s[1:]]
                if kind=='filegroup':
                    for x in fg.get('srcs',[]):out+=[p for p in self.expand(self.src/fdir,x)]
                elif kind=='genrule':out.append(('genrule',s[1:]))
                else:raise RuntimeError('Unsupported source module %s (%s)'%(s,kind))
            else:out+=self.expand(base,s)
        return [p for p in out if isinstance(p,tuple) or str(p) not in excludes]
    def expand(self,base,pattern):
        if '*' not in pattern:
            p=base/pattern;require(p.is_file(),'Missing Android.bp source '+str(p.relative_to(self.src)));return [p]
        rx=re.compile('^'+re.escape(pattern).replace(r'\*\*/',r'(?:.*/)?').replace(r'\*',r'[^/]*')+'$')
        found=sorted(p for p in base.rglob('*') if p.is_file() and rx.match(p.relative_to(base).as_posix()))
        require(found,'Glob matches nothing: '+pattern);return found

# ---------------------------------------------------------------- Soong flags
class Flags:
    """The global flag tables (cc/config/global.go, x86_64_device.go) for a device x86_64 module."""
    def __init__(self,src):
        g=(src/'build/soong/cc/config/global.go').read_text();s=build.ARCHES[ARCH]['soong'];x=(src/('build/soong/cc/config/%s_device.go'%s)).read_text();self.g=g
        L=build.go_list
        self.common_cflags=L(g,'commonGlobalCflags')+['-ftrivial-auto-var-init=zero']  # + -g (CLANG_DEFAULT_DEBUG_LEVEL unset): left out, see the module docstring
        if ARCH=='arm':self.common_cflags.append('-g')  # BIONIC_STOP_UNWIND's .cfi needs a frame, which 32-bit ARM code has for debug information only; stripped below
        self.common_conly=L(g,'commonGlobalConlyflags') if re.search(r'commonGlobalConlyflags\s*=\s*\[\]string\{\s*\n',g) else []
        self.common_asflags=[f for f in L(g,'commonGlobalAsflags') if not f.startswith('-fdebug-default-version')]
        self.device_cflags=L(g,'deviceGlobalCflags');self.device_cppflags=L(g,'deviceGlobalCppflags');self.common_cppflags=L(g,'commonGlobalCppflags')
        self.no_override=L(g,'noOverrideGlobalCflags');self.external=L(g,'extraExternalCflags');self.no_override_external=L(g,'noOverrideExternalGlobalCflags')
        self.x64_cflags=L(x,s+'Cflags');self.device_go=x;self.arch_variant=(L(x,'armToolchainCflags') if ARCH=='arm' else [])+build.go_map_entry(x,s+'ArchVariantCflags',build.ARCHES[ARCH]['variant'])
        self.x64_cppflags=L(x,'armCppflags') if ARCH=='arm' else [];self.x64_ldflags=L(x,s+'Ldflags')+(L(x,'armFixCortexA8LdFlags') if ARCH=='arm' else [])
        require(ARCH=='arm' or re.search(s+r'Cppflags\s*=\s*\[\]string\{\}',x),s+'Cppflags is no longer empty')
        ld=L(g,'deviceGlobalLdflags')+L(g,'commonGlobalLldflags')+['-Wl,--compress-debug-sections=zstd']+self.x64_ldflags+['-Wl,-z,max-page-size=4096']
        self.ldflags=[v for v in ld if v!='-fuse-ld=lld']+['-fuse-ld=lld']
        self.c_std=re.search(r'CStdVersion\s*=\s*"([^"]+)"',g).group(1);self.cpp_std=re.search(r'CppStdVersion\s*=\s*"([^"]+)"',g).group(1)
        for literal,where in (('"-nostdlibinc"','cc/compiler.go'),('"-D__ANDROID_APEX__"','cc/compiler.go'),('"-DANDROID_STRICT"','cc/compiler.go'),
                              ('"-fPIC"','cc/library.go'),('"-nostdlib"','cc/library.go'),('"-Wl,--gc-sections"','cc/library.go'),
                              ('"-Wl,--no-undefined"','cc/linker.go'),('"-Wl,--pack-dyn-relocs=none"','cc/linker.go'),('"-Wl,--pack-dyn-relocs=android+relr"','cc/linker.go')):
            require(literal in (src/'build/soong'/where).read_text(),'Implicit Soong flag not found in pinned source: '+literal)

def compile_command(tree,flags,tc,m,path,exports,generated_dirs,lang):
    """Soong's composition (cc/builder.go) for one source of module m."""
    mp=m['properties'];mdir=tree.src/m['module_dir'];external=m['module_dir'].startswith('external/')
    target=[tc['compile_target']]
    common_global=target+['-nostdlibinc']+flags.x64_cflags+flags.arch_variant+flags.common_cflags+flags.device_cflags+(flags.external if external else [])+['-D__ANDROID_APEX__']+build.instruction_set(mp,flags.device_go)
    local_common=[]
    for d in mp.get('local_include_dirs',[]):local_common.append('-I'+str(mdir/d))
    for d in mp.get('include_dirs',[]):local_common.append('-I'+str(tree.src/d))
    local_common.append('-I'+str(mdir))
    # A library compiles with its own exported directories (cc/library.go, flagExporter in compilerFlags).
    if m['module_type'] in ('cc_library','cc_library_static','cc_library_shared'):
        local_common+=['-I'+str(mdir/d) for d in mp.get('export_include_dirs',[])]
        exports={'include':exports['include'],'system':[mdir/d for d in mp.get('export_system_include_dirs',[])]+exports['system']}
    local_common+=['-I'+str(d) for d in generated_dirs]+['-I'+str(d) for d in exports['include']]
    system=['-isystem'+str(d) for d in exports['system']]
    if lang=='asm':
        return common_global+target+flags.common_asflags+local_common+split_flags(mp.get('asflags',[]))+system
    cflags_global=target+['-fPIC']+([] if external else ['-DANDROID_STRICT'])
    local_c=split_flags(mp.get('cflags',[]))
    if lang=='c':
        return common_global+cflags_global+flags.common_conly+local_common+local_c+['-std='+mp.get('c_std',flags.c_std)]+split_flags(mp.get('conlyflags',[]))+system+flags.no_override+(flags.no_override_external if external else [])
    cpp_std=mp.get('cpp_std',flags.cpp_std)
    rtti=['-frtti'] if mp.get('rtti') else ['-fno-rtti']
    return common_global+cflags_global+flags.common_cppflags+flags.device_cppflags+flags.x64_cppflags+local_common+local_c+['-std='+cpp_std]+split_flags(mp.get('cppflags',[]))+rtti+system+flags.no_override+(flags.no_override_external if external else [])
def norm(name):
    """A module reference: //path:name names the module `name`."""
    return name.split(':')[-1] if name.startswith('//') else name
def split_flags(values):
    out=[]
    for c in values:out+=c.split(' ',1) if c.startswith('-include ') else [c]
    return out

class Builder:
    def __init__(self,tree,flags,tc,work,jobs):
        self.tree=tree;self.flags=flags;self.tc=tc;self.work=work;self.jobs=jobs;self.generated={};self.commands=[];self.modules=[];self.prebuilts=[]
    def exports(self,name,variant,seen=None):
        """Include directories a dependency exports (export_include_dirs, export_system_include_dirs and
        the headers of its header libraries it re-exports)."""
        seen=seen if seen is not None else set()
        if name in seen:return {'include':[],'system':[]}
        seen.add(name);m=self.tree.resolve(name,variant);mp=m['properties'];mdir=self.tree.src/m['module_dir']
        out={'include':[mdir/d for d in mp.get('export_include_dirs',[])],'system':[mdir/d for d in mp.get('export_system_include_dirs',[])]}
        # Soong re-exports what whole_static_libs export (cc.go, depsToPaths: whole static dependencies).
        for d in map(norm,mp.get('whole_static_libs',[])):
            if d in PREBUILT_SUBSTITUTES or self.tree.kind(d).startswith('rust_'):continue
            e=self.exports(d,'static',seen);out['include']+=e['include'];out['system']+=e['system']
        for key,deps in (('export_header_lib_headers','header_libs'),('export_static_lib_headers','static_libs'),('export_shared_lib_headers','shared_libs')):
            for d in mp.get(key,[]):
                require(d in mp.get(deps,[])+mp.get('whole_static_libs',[]),'Re-exported library is not a dependency: '+d)
                e=self.exports(d,'static',seen);out['include']+=e['include'];out['system']+=e['system']
        return out
    def dependency_exports(self,m):
        mp=m['properties'];out={'include':[],'system':[]}
        for key in ('header_libs','whole_static_libs','static_libs','shared_libs'):
            for d in map(norm,mp.get(key,[])):
                if d in PREBUILT_SUBSTITUTES or self.tree.kind(d).startswith('rust_'):continue
                e=self.exports(d,'static');out['include']+=[p for p in e['include'] if p not in out['include']];out['system']+=[p for p in e['system'] if p not in out['system']]
        return out
    def genrule(self,name):
        """The genrules libc uses: gensyscalls, generate-version-script and fs_config_generator (aidarray)."""
        if name in self.generated:return self.generated[name]
        kind,g,gdir=self.tree.modules[name];require(kind=='genrule','Not a genrule: '+name)
        out=self.work/'gen'/name;out.mkdir(parents=True);dst=out/g['out'][0];tool=g['tools'][0];cmd=g['cmd']
        srcs=[]
        for s in g.get('srcs',[]):
            if s.startswith(':'):srcs+=[p for p in self.tree.sources({'module_dir':self.tree.modules[s[1:]][2],'properties':{'srcs':self.tree.modules[s[1:]][1]['srcs']}})]
            else:srcs.append(self.tree.src/gdir/s)
        if tool=='gensyscalls':
            m=re.fullmatch(r'\$\(location gensyscalls\) (\w+) \$\(in\) > \$\(out\)',cmd);require(m,'Unexpected gensyscalls rule')
            dst.write_text(run([sys.executable,'-I',self.tree.src/'bionic/libc/tools/gensyscalls.py',m.group(1),srcs[0]]))
        elif tool=='generate-version-script':
            m=re.fullmatch(r'\$\(location generate-version-script\) (\w+) \$\(in\) \$\(out\)',cmd);require(m,'Unexpected version script rule')
            run([sys.executable,'-I',self.tree.src/'bionic/tools/generate-version-script.py',m.group(1),srcs[0],dst])
        elif tool=='fs_config_generator':
            require(cmd=='$(location fs_config_generator) aidarray $(in) > $(out)','Unexpected fs_config_generator rule')
            dst.write_text(run([sys.executable,'-I',self.tree.src/'build/make/tools/fs_config/fs_config_generator.py','aidarray',srcs[0]]))
        else:raise RuntimeError('Unsupported genrule tool '+tool)
        self.generated[name]=dst;return dst
    def closure(self,name,variant):
        """The module and its whole_static_libs, recursively (each in its static variant)."""
        order=[];seen=set()
        def visit(n,v):
            if n in seen:return
            seen.add(n)
            if n in PREBUILT_SUBSTITUTES:self.prebuilts.append(n);return
            m=self.tree.resolve(n,v);order.append(m)
            for d in m['properties'].get('whole_static_libs',[]):visit(norm(d),'static')
        visit(name,variant);return order
    def compile(self,modules,extra_cflags=()):
        jobs=[];objects=[]
        for m in modules:
            if m['module_type'].startswith('rust_'):continue
            mp=m['properties'];exports=self.dependency_exports(m)
            gen_dirs=[self.genrule(g).parent for g in mp.get('generated_headers',[])]
            entry={'module':m['name'],'module_dir':m['module_dir'],'variant':m['variant'],'applied_layers':m['applied_layers'],
                   'cflags':mp.get('cflags',[]),'cppflags':mp.get('cppflags',[]),'conlyflags':mp.get('conlyflags',[]),'asflags':mp.get('asflags',[]),
                   'include_dirs':mp.get('include_dirs',[]),'local_include_dirs':mp.get('local_include_dirs',[]),'header_libs':mp.get('header_libs',[]),
                   'whole_static_libs':mp.get('whole_static_libs',[]),'static_libs':mp.get('static_libs',[]),'shared_libs':mp.get('shared_libs',[]),
                   'generated_headers':mp.get('generated_headers',[]),'sources':0}
            for s in self.tree.sources(m):
                if isinstance(s,tuple):s=self.genrule(s[1])
                suffix=s.suffix;lang={'.c':'c','.cpp':'c++','.cc':'c++','.S':'asm'}.get(suffix)
                require(lang,'Unsupported source type '+str(s))
                rel=s.relative_to(self.tree.src) if self.tree.src in s.parents else Path('gen')/s.name
                obj=self.work/'objects'/m['name']/(str(rel)+'.o');obj.parent.mkdir(parents=True,exist_ok=True)
                tool=self.tc['clangxx'] if lang=='c++' else self.tc['clang']
                # Soong compiles from the tree root with relative paths: __FILE__ (assert, async_safe_fatal)
                # must not depend on where the sources or generated files are.
                prefix=['-ffile-prefix-map=%s/='%self.tree.src,'-ffile-prefix-map=%s/=out/soong/.intermediates/'%(self.work/'gen')]
                if ARCH=='arm':prefix+=['-fdebug-compilation-dir=.','-ffile-prefix-map=%s/=ndk/'%self.tc['ndk']]  # the build ID covers the debug information
                argv=[tool]+compile_command(self.tree,self.flags,self.tc,m,s,exports,gen_dirs,lang)+list(extra_cflags)+['-Wno-unknown-warning-option']+NEWER_WARNINGS+prefix+['-c',s,'-o',obj]
                jobs.append(argv);objects.append(obj);entry['sources']+=1
            self.modules.append(entry)
        def one(argv):run(argv,log=str(argv[-1])+'.log');return argv[-1]
        with concurrent.futures.ThreadPoolExecutor(max(1,self.jobs)) as pool:list(pool.map(one,jobs))
        self.commands+=[[str(v) for v in j] for j in jobs];return objects
    def own_debug(self):
        # arm's flags have -g, and the build ID covers the debug information: no path of this checkout in it (as compile() does).
        return ['-fdebug-compilation-dir=.','-ffile-prefix-map=%s/=ndk/'%self.tc['ndk']] if ARCH=='arm' else []
    def archive(self,name,objects):
        a=self.work/'archives'/('%s.a'%name);a.parent.mkdir(parents=True,exist_ok=True)
        run([self.tc['ar'],'crsD',a]+objects);return a

# ---------------------------------------------------------------- Rust (libicu4x_bionic)
def rust_build(tree,lock,work,report):
    """bionic's ICU4X wrapper (rust_ffi_static libicu4x_bionic) and its crates, compiled with rustc as
    Soong's rust/ rules do: each rust_library as an rlib for x86_64-linux-android (GlobalRustFlags,
    the device flags, x86_64's, the module's edition, features, cfgs and flags), each proc macro and
    host library for the build host; the static library bundles them with the standard library."""
    rl=lock['rust'];rustc=shutil.which('rustc');require(rustc,'rustc required')
    env=dict(os.environ,RUSTUP_TOOLCHAIN=rl['version'],RUSTC_BOOTSTRAP='1')
    version=subprocess.run([rustc,'-vV'],env=env,capture_output=True,text=True,check=True).stdout.splitlines()
    info=dict(l.split(': ',1) for l in version[1:] if ': ' in l)
    require(info.get('release')==rl['version'] and info.get('commit-hash')==rl['commit_hash'],'rustc %s is not the pinned %s'%(info,rl))
    sysroot=subprocess.run([rustc,'--print','sysroot'],env=env,capture_output=True,text=True,check=True).stdout.strip()
    triple=build.ARCHES[ARCH].get('rust',build.ARCHES[ARCH]['triple']);rust_arch={'x86_64':'x86_64','arm64':'Arm64','arm':'Arm'}[ARCH]
    require((Path(sysroot)/'lib/rustlib'/triple/'lib').is_dir(),'The pinned Rust toolchain lacks the %s standard library'%triple)
    rg=(tree.src/'build/soong/rust/config/global.go').read_text();rx=(tree.src/('build/soong/rust/config/%s_device.go'%ARCH)).read_text()
    globl=[f for f in build.go_list(rg,'GlobalRustFlags') if f not in ('--color=always','-C debuginfo=2')];device=build.go_list(rg,'deviceGlobalRustFlags');x64=build.go_list(rx,rust_arch+'RustFlags')
    require(re.search(r'RustDefaultVersion\s*=\s*"%s"'%re.escape(rl['version']),rg),'Soong pins another Rust version')
    def argv(fl):return sum((f.split(' ',1) for f in fl),[])
    out=work/'rust';out.mkdir(parents=True);built={};rows=[]
    def crate(name,host):
        key=(name,host)
        if key in built:return built[key]
        kind,p,mdir=tree.modules[name];mp=tree.with_defaults(name)
        require(kind in ('rust_library','rust_library_host','rust_proc_macro','rust_ffi_static'),'Unexpected Rust module type %s for %s'%(kind,name))
        proc=kind=='rust_proc_macro';on_host=host or proc or kind=='rust_library_host'
        deps=[crate(norm(d),on_host) for d in mp.get('rustlibs',[])]+[crate(norm(d),True) for d in mp.get('proc_macros',[])]
        crate_name=mp['crate_name'];root=tree.src/mdir/(mp.get('crate_root') or mp['srcs'][0])
        ctype='proc-macro' if proc else 'staticlib' if kind=='rust_ffi_static' else 'rlib'
        dst=out/('host' if on_host else 'device')/('lib%s.%s'%(crate_name,{'proc-macro':'so','staticlib':'a','rlib':'rlib'}[ctype]));dst.parent.mkdir(exist_ok=True)
        cmd=[rustc,'--crate-name',crate_name,'--crate-type',ctype,'--edition',mp.get('edition','2021'),root,'-o',dst]
        cmd+=argv(globl)+(argv(device+x64)+['--target',triple] if not on_host else [])
        for f in mp.get('features',[]):cmd+=['--cfg','feature="%s"'%f]
        for c in mp.get('cfgs',[]):cmd+=['--cfg',c]
        cmd+=argv(mp.get('flags',[]))+['--remap-path-prefix=%s/='%tree.src]
        for d in deps:cmd+=['--extern','%s=%s'%(d['crate_name'],d['file'])]
        cmd+=['-L','dependency=%s'%(out/'host'),'-L','dependency=%s'%(out/('host' if on_host else 'device'))]
        if proc:cmd+=['--extern','proc_macro']
        env2=dict(env,CARGO_PKG_VERSION=mp.get('cargo_pkg_version',''),CARGO_PKG_NAME=crate_name.replace('_','-'),CARGO_CRATE_NAME=crate_name,
                  CARGO_MANIFEST_DIR=str(tree.src/mdir))
        r=subprocess.run([str(c) for c in cmd],env=env2,cwd=tree.src,capture_output=True,text=True)
        (dst.parent/(crate_name+'.log')).write_text(r.stdout+r.stderr)
        require(r.returncode==0,'rustc failed for %s: %s'%(name,r.stderr[-4000:]))
        built[key]={'crate_name':crate_name,'file':dst,'module':name,'host':on_host,'type':ctype}
        rows.append({'module':name,'module_dir':mdir,'crate_type':ctype,'host':on_host,'edition':mp.get('edition','2021'),'features':mp.get('features',[]),
                     'cfgs':mp.get('cfgs',[]),'command':[str(c) for c in cmd]})
        return built[key]
    lib=crate('libicu4x_bionic',False)
    report['rust']={'rustc':info,'sysroot_target':triple,'global_flags':globl,'device_flags':device+x64,'crates':rows,
                    'omitted_flags':['--color=always','-C debuginfo=2 (no debug information, as for the C/C++ sources)'],
                    'env':{'RUSTC_BOOTSTRAP':'1 (Soong uses -Z flags; Android builds its rustc with them allowed)'}}
    return lib['file']

# ---------------------------------------------------------------- link and inspect
def link_shared(builder,name,soname,objects,whole_archives,static_archives,shared_libs,version_script,pack,out,extra_ldflags=(),crt=None):
    """crt: (crtbegin_so objects, crtend_so objects) for a library Soong links with its CRT objects
    (cc/linker.go: crtbegin first, crtend last); libc, libdl and ld-android are nocrt."""
    tc=builder.tc;f=builder.flags;lib=builder.work/(name+'.unstripped')
    argv=[tc['clang'],tc['target'],'-nostdlib']+f.ldflags+['-Wl,--gc-sections','-shared','-Wl,-soname,'+soname,'-Wl,--no-undefined',
          '-Wl,--pack-dyn-relocs='+('android+relr' if pack else 'none'),'-Wl,--exclude-libs,'+tc['builtins'].name]+list(extra_ldflags)
    if version_script:argv.append('-Wl,--version-script,'+str(version_script))
    argv+=(list(crt[0]) if crt else [])+objects
    if whole_archives:argv+=['-Wl,--whole-archive']+whole_archives+['-Wl,--no-whole-archive']
    argv+=static_archives+[tc['builtins']]+shared_libs+(list(crt[1]) if crt else [])+['-o',lib]
    run(argv,log=builder.work/(name+'.link.log'));return lib,[str(v) for v in argv]

GLUE=ROOT/'art/windows/bionic/androdos_ld.cpp'
GLUE_EXPORTS=['androdos_bionic_init','androdos_bionic_attach_thread','androdos_bionic_stack_guard','androdos_bionic_register_tls',
              'androdos_bionic_set_threads','androdos_bionic_end_thread']
LOG=ROOT/'art/windows/bionic/arm64_log.c'
def build_log(builder,libc_lib,out):
    """liblog.so of ARM app libraries (art/windows/bionic/arm64_log.c), compiled as a C source of
    libc_bionic would be and linked against the libc.so above; the x86_64 one is host code of the engine."""
    m=builder.tree.resolve('libc_bionic','static');exports=builder.dependency_exports(m)
    gen_dirs=[builder.genrule(g).parent for g in m['properties'].get('generated_headers',[])]
    obj=builder.work/'objects/arm64_log.o'
    argv=[builder.tc['clang']]+compile_command(builder.tree,builder.flags,builder.tc,m,LOG,exports,gen_dirs,'c')+['-std=gnu17','-fvisibility=hidden','-Wno-unknown-warning-option']+NEWER_WARNINGS+[
          '-ffile-prefix-map=%s/='%builder.tree.src,'-ffile-prefix-map=%s/=art/windows/bionic/'%LOG.parent]+builder.own_debug()+['-c',LOG,'-o',obj]
    run(argv,log=str(obj)+'.log')
    lib,cmd=link_shared(builder,'liblog.so','liblog.so',[obj],[],[],[libc_lib],None,True,out)
    final=out/'liblog.so';run([builder.tc['strip'],'--strip-all','-o',final,lib])
    d=build.inspect_library(final,builder.tc['readelf'],out);(out/'readelf-liblog.so.txt').write_text((out/'readelf.txt').read_text());(out/'readelf.txt').unlink()
    require(d['needed']==['libc.so'] and d['soname']==['liblog.so'],'Unexpected ARM liblog.so')
    return {'file':'liblog.so','bytes':final.stat().st_size,'sha256':sha(final),'source':str(LOG.relative_to(ROOT)),'source_sha256':sha(LOG),
            'compile_command':[str(v) for v in argv],'link_command':cmd,'exported':sorted(d['exported']),'imported':sorted(d['imported']),'relocation_types':d['types']}

def build_glue(builder,out):
    """The AndroDos loader glue (art/windows/bionic/androdos_ld.cpp), compiled as a source of
    libc_bionic would be (its include directories, its dependencies' exported headers, its flags)
    plus what code that runs before libc needs (hidden visibility, no stack protector, no
    FORTIFY, freestanding), and linked as ld-android.so with no dependency."""
    m=builder.tree.resolve('libc_bionic','static');exports=builder.dependency_exports(m)
    gen_dirs=[builder.genrule(g).parent for g in m['properties'].get('generated_headers',[])]
    extra=['-fvisibility=hidden','-fno-stack-protector','-U_FORTIFY_SOURCE','-ffreestanding','-fno-builtin']
    if ARCH=='arm64':extra.append('-mno-outline-atomics')  # compiler-rt's helpers for them call libc
    obj=builder.work/'objects/androdos_ld.o'
    argv=[builder.tc['clangxx']]+compile_command(builder.tree,builder.flags,builder.tc,m,GLUE,exports,gen_dirs,'c++')+extra+['-Wno-unknown-warning-option']+NEWER_WARNINGS+[
          '-ffile-prefix-map=%s/='%builder.tree.src,'-ffile-prefix-map=%s/=art/windows/bionic/'%GLUE.parent]+builder.own_debug()+['-c',GLUE,'-o',obj]
    run(argv,log=str(obj)+'.log')
    lib,cmd=link_shared(builder,'androdos-ld-android.so','ld-android.so',[obj],[],[],[],None,True,out)
    final=out/'ld-android.so';run([builder.tc['strip'],'--strip-all','-o',final,lib])
    d=build.inspect_library(final,builder.tc['readelf'],out);(out/'readelf-ld-android.so.txt').write_text((out/'readelf.txt').read_text());(out/'readelf.txt').unlink()
    require(d['needed']==[] and d['soname']==['ld-android.so'] and not d['imported'],'The loader glue must have no dependency: %r %r'%(d['needed'],d['imported']))
    loader=['__loader_'+n for n in ('shared_globals','dlopen','android_dlopen_ext','dlsym','dlvsym','dlclose','dlerror','dladdr','dl_iterate_phdr',
            'android_get_application_target_sdk_version','android_set_application_target_sdk_version','android_get_LD_LIBRARY_PATH',
            'android_update_LD_LIBRARY_PATH','add_thread_local_dtor','remove_thread_local_dtor','android_get_exported_namespace',
            'android_handle_signal','android_set_16kb_appcompat_mode','android_create_namespace','android_init_anonymous_namespace',
            'android_link_namespaces','android_link_namespaces_all_libs','android_dlwarning','cfi_fail')]+['rtld_db_dlactivity']
    arm={'arm64':['androdos_bionic_static_tls','androdos_bionic_set_tls_get_addr','androdos_bionic_tlsdesc'],
         'arm':['androdos_bionic_static_tls','__loader_dl_unwind_find_exidx']}.get(ARCH,[])
    require(sorted(d['exported'])==sorted(loader+GLUE_EXPORTS+arm),'Unexpected loader glue exports: %r'%sorted(d['exported']))
    return {'file':'ld-android.so','bytes':final.stat().st_size,'sha256':sha(final),'source':str(GLUE.relative_to(ROOT)),'source_sha256':sha(GLUE),
            'compile_command':[str(v) for v in argv],'link_command':cmd,'exported':sorted(d['exported']),'relocation_types':d['types'],
            'note':'AndroDos code (not ld-android.so from AOSP, which is a stub the linker shadows): the linker interface libc.so and libdl.so import'}

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--output',required=True);p.add_argument('--cache',required=True)
    p.add_argument('--work',required=True,help='Scratch directory for sources and objects (keep it outside uploaded directories)')
    p.add_argument('--ndk',help='NDK root; default: the pinned revision under $ANDROID_HOME/ndk')
    p.add_argument('--sources',help='Development only: an already verified source tree (framework-native-sources.py output)')
    p.add_argument('--api',type=int,default=36,help='API level of the NDK compiler runtime (its builtins and libunwind)')
    p.add_argument('--arch',choices=sorted(build.ARCHES),default='x86_64')
    p.add_argument('--jobs',type=int,default=os.cpu_count() or 2);a=p.parse_args();global ARCH;ARCH=a.arch;target=build.use_arch(a.arch)
    loader_relocations=build.LOADER_RELOCATIONS|{target['relocation']+r for r in LOADER_TLS_IFUNC[a.arch]}
    out=Path(a.output).resolve();require(not out.exists() or not any(out.iterdir()),'Output directory must be empty');out.mkdir(parents=True,exist_ok=True)
    work=Path(a.work).resolve();require(not work.exists(),'Work directory exists: '+str(work));work.mkdir(parents=True)
    report={'built':False,'lock':str(LOCK.relative_to(ROOT)),'lock_sha256':sha(LOCK),'target':'%s%d'%(target['triple'],FUTURE_API)}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
    try:
        lock=json.loads(LOCK.read_text())
        if a.sources:src=Path(a.sources).resolve();report['inputs']={'development_sources':str(src)}
        else:src,lock,report['inputs']=build.fetch_sources('bionic-libc',a.cache,work,LOCK)
        release_flags={}
        for rel in lock['release_flags']:
            text=(src/rel).read_text();name=re.search(r'name:\s*"(\w+)"',text).group(1);val=re.search(r'bool_value:\s*(true|false)',text)
            require(val,'Unsupported release flag '+name);release_flags[name]=val.group(1)=='true'
        tree=Tree(src,release_flags)
        for bp in lock['blueprints']:tree.load(bp)
        flags=Flags(src);tc=build.ndk_toolchain(a.ndk,lock,a.api,FUTURE_API);report['compiler']=tc['report']
        bins=tc['ndk']/'toolchains/llvm/prebuilt/linux-x86_64/bin';tc['ar']=bins/'llvm-ar';tc['objdump']=bins/'llvm-objdump'
        unwind=bins.parent/'lib/clang'
        unwinds=sorted(unwind.glob('*/lib/linux/%s/libunwind.a'%target['runtime']));require(len(unwinds)==1,'NDK libunwind.a not found')
        # libunwind-exported (the platform's LLVM libunwind built without hidden visibility; libc.so
        # exports the unwinder API through its version script) from the NDK's libunwind.a (the same
        # LLVM component, built with hidden visibility): its hidden global symbols made default, under
        # the platform prebuilt's name (deviceGlobalLdflags hide an archive named libunwind.a).
        (work/'archives').mkdir();tc['unwind']=work/'archives/libunwind-exported.a';tc['unwind_source']=unwinds[0]
        hidden=sorted({l.split()[7] for l in run([tc['readelf'],'-s','-W',unwinds[0]]).splitlines()
                       if len(l.split())>=8 and l.split()[4]=='GLOBAL' and l.split()[5]=='HIDDEN' and l.split()[6]!='UND'})
        require(hidden and '_Unwind_Backtrace' in hidden,'Unexpected NDK libunwind.a')
        (work/'unwind-visibility.txt').write_text('\n'.join(hidden)+'\n')
        run([bins/'llvm-objcopy','--set-symbols-visibility=%s=default'%(work/'unwind-visibility.txt'),unwinds[0],tc['unwind']])
        tc['unwind_made_default']=hidden
        tc['exported_builtins']=[build.exported_builtins(tc,work)] if a.arch=='arm' else []
        builder=Builder(tree,flags,tc,work,a.jobs)

        # 1. libc: the shared variant and its whole_static_libs.
        require(tree.kind('libc')=='cc_library','libc is not a cc_library')
        libc=builder.closure('libc','shared');lp=libc[0]['properties']
        require(lp.get('nocrt') is True and lp.get('stl')=='none' and lp.get('system_shared_libs')==[] and lp.get('pack_relocations') is False,'Unexpected libc linkage properties')
        require(sorted(lp.get('shared_libs',[]))==['ld-android','libdl'] and lp.get('static_libs')==['libdl_android']+(['libclang_rt.builtins-exported'] if a.arch=='arm' else []),'Unexpected libc dependencies: %r %r'%(lp.get('shared_libs'),lp.get('static_libs')))
        prebuilts=[m for m in libc if tree.kind(m['name']) not in ('cc_library','cc_library_static','rust_ffi_static')]
        require(not prebuilts,'Unexpected module types in libc: %r'%[(m['name'],tree.kind(m['name'])) for m in prebuilts])
        require(builder.prebuilts==['libunwind-exported'],'Unexpected prebuilt modules: %r'%builder.prebuilts)
        rust=[m['name'] for m in libc if tree.kind(m['name']).startswith('rust_')];require(rust==['libicu4x_bionic'],'Unexpected Rust modules: %r'%rust)
        report['blueprint']={'files':tree.files,'release_flag_selects':tree.selects,'unresolved_defaults':tree.unresolved_defaults,
                             'libc_whole_static_closure':[{'module':m['name'],'type':tree.kind(m['name']),'variant':m['variant']} for m in libc]}
        objects=builder.compile(libc)
        rust_lib=rust_build(tree,lock,work,report)

        # 2. Static libraries: libdl_android (static variant).
        dla=builder.closure('libdl_android','static');dl_android=builder.archive('libdl_android',builder.compile(dla))

        # 3. ld-android.so (link stub) and libdl.so; their version scripts as Soong passes them.
        ld=builder.closure('ld-android','shared');ldp=ld[0]['properties']
        ld_lib,ld_cmd=link_shared(builder,'ld-android.so','ld-android.so',builder.compile(ld),[],[],[],src/ld[0]['module_dir']/ldp['version_script'],True,out)
        dl=builder.closure('libdl','shared');dlp=dl[0]['properties'];require(dlp.get('shared_libs')==['ld-android'],'Unexpected libdl dependencies')
        dl_vs=builder.genrule(dlp['version_script'].lstrip(':'))
        dl_lib,dl_cmd=link_shared(builder,'libdl.so','libdl.so',builder.compile(dl),[],[],[ld_lib],dl_vs,True,out)

        # 4. libc.so.
        vs=builder.genrule(lp['version_script'].lstrip(':'))
        libc_lib,libc_cmd=link_shared(builder,'libc.so','libc.so',objects,[rust_lib,tc['unwind']],[dl_android]+tc['exported_builtins'],[ld_lib,dl_lib],vs,False,out)
        # 4b. libstdc++.so: bionic's own small C++ runtime (operator new/delete, the static-local
        # guards, __cxa_pure_virtual; bionic/libc/Android.bp "libstdc++"), which NDK libraries built
        # for the "system" STL link (libGDX's libgdx.so). Linked as Soong links a cc_library with the
        # default CRT objects against the libc.so above (its system_shared_libs), with its static
        # libasync_safe and its x86_64 version script.
        sp=builder.closure('libstdc++','shared');spp=sp[0]['properties']
        require(len(sp)==1 and spp.get('static_libs')==['libasync_safe'] and spp.get('stl')=='none' and spp.get('system_shared_libs')==['libc']
                and not spp.get('nocrt') and not spp.get('shared_libs'),'Unexpected libstdc++ module: %r'%{k:spp.get(k) for k in ('static_libs','stl','system_shared_libs','nocrt','shared_libs')})
        require([tree.kind(n) for n in ('crtbegin_so','crtbrand','crtend_so')]==['cc_object']*3,'Unexpected CRT object modules')
        safe=builder.archive('libasync_safe',builder.compile(builder.closure('libasync_safe','static')))
        crt_begin=builder.compile([tree.resolve('crtbegin_so','shared')])+builder.compile([tree.resolve('crtbrand','shared')])
        crt_end=builder.compile([tree.resolve('crtend_so','shared')])
        sp_vs=builder.genrule(spp['version_script'].lstrip(':'))
        std_lib,std_cmd=link_shared(builder,'libstdc++.so','libstdc++.so',builder.compile(sp),[],[safe],[libc_lib],sp_vs,spp.get('pack_relocations',True) is not False,out,crt=(crt_begin,crt_end))
        report['link_commands']={'libc.so':libc_cmd,'libdl.so':dl_cmd,'libstdc++.so':std_cmd,'ld-android.so (AOSP link stub, not shipped)':ld_cmd}
        report['loader_glue']=build_glue(builder,out)
        if a.arch!='x86_64':report['log']=build_log(builder,libc_lib,out)
        report['substitutions']={'compiler':'NDK clang (pinned revision) for the platform clang',
                                 'libunwind-exported':{'source':str(tc['unwind_source'].relative_to(tc['ndk'])),'sha256':sha(tc['unwind_source']),'made_default_visibility':tc['unwind_made_default'],
                                                        'why':'the platform\'s libunwind-exported is a clang prebuilt (prebuilts/clang/host/linux-x86) of the same LLVM libunwind without hidden visibility'},
                                 'libclang_rt.builtins':str(tc['builtins'].relative_to(tc['ndk'])),'rust':'upstream rustc %s (Soong\'s RustDefaultVersion) and its %s std'%(lock['rust']['version'],target['triple'])}

        # 5. Strip as Soong does for keep_symbols (libc) and for the others (strip all); inspect.
        results={}
        for name,lib,keep in (('libc.so',libc_lib,True),('libdl.so',dl_lib,False),('libstdc++.so',std_lib,False)):
            final=out/name;run([tc['strip'],'--strip-debug' if keep else '--strip-all','-o',final,lib])
            d=build.inspect_library(final,tc['readelf'],out);(out/('readelf-%s.txt'%name)).write_text((out/'readelf.txt').read_text());(out/'readelf.txt').unlink()
            results[name]=d
            g=GOOGLE[name]
            report.setdefault('libraries',{})[name]={'file':name,'bytes':final.stat().st_size,'sha256':sha(final),'unstripped_sha256':sha(lib),'soname':d['soname'],
                'dt_needed':d['needed'],'exported_symbol_count':len(d['exported']),'exported_versions':sorted(set(d['versions'].values())),
                'imported_symbols':sorted(d['imported']),'relocation_types':d['types'],'relocation_types_unsupported_by_loader':[t for t in d['types'] if t not in loader_relocations],
                'google':g,'dt_needed_equal_google':d['needed']==g['dt_needed']}
            require(d['soname']==[name] and d['needed']==g['dt_needed'],'%s: unexpected SONAME/DT_NEEDED %r'%(name,d['needed']))
        lc=report['libraries']['libc.so']
        lc['imports_missing_vs_google']=sorted(set(GOOGLE['libc.so']['imports'])-set(lc['imported_symbols']))
        lc['imports_extra_vs_google']=sorted(set(lc['imported_symbols'])-set(GOOGLE['libc.so']['imports']))
        require(not [t for t in lc['relocation_types'] if t not in loader_relocations],'Relocation types the loader lacks: %r'%lc['relocation_types'])
        report['blueprint']['modules']=builder.modules;report['compile_commands']=builder.commands

        # 6. Licenses travel with the binaries.
        lic=out/'licenses';lic.mkdir()
        for row in lock['licenses']:
            shutil.copyfile(src/row['license_text'],lic/row['file']);row['sha256']=sha(lic/row['file'])
        report['licenses']=lock['licenses']
        # 7. The pinned outputs: a deliberate change of source, flags or toolchain updates them.
        produced=dict({n:(r['sha256'],r['bytes']) for n,r in report['libraries'].items()},**{'ld-android.so':(report['loader_glue']['sha256'],report['loader_glue']['bytes'])})
        if 'log' in report:produced['liblog.so']=(report['log']['sha256'],report['log']['bytes'])
        report['output_pinned']={n:(r['sha256'],r['bytes']) for n,r in build.pinned_output(lock,'outputs').items()}==produced
        require(report['output_pinned'],'Outputs are not the pinned ones: '+json.dumps(produced))
        report['built']=True
    except BaseException as e:report['error']=str(e)[-8000:];raise
    finally:save()
    print(json.dumps({n:{k:v for k,v in r.items() if k in ('sha256','bytes','exported_symbol_count','dt_needed','imports_extra_vs_google','imports_missing_vs_google')} for n,r in report.get('libraries',{}).items()}|{'built':report['built']}))
if __name__=='__main__':main()
