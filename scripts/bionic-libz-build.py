"""Build the original Android libz.so (external/zlib) for x86_64 Android from pinned AOSP source.

The sources (platform/external/zlib of android-16.0.0_r1, bionic/libc's
Android.bp for the defaults libz uses, the fdo_profile list of
toolchain/pgo-profiles and the Soong Go files that add flags) are fetched and
tree-verified by framework-native-sources.py with the `bionic-libz` profile
(art/framework/bionic-libz-inputs.lock.json).

Everything is shared with scripts/bionic-libm-build.py: the Blueprint parser
resolves the `libz` cc_library (libz_defaults, bug_24465209_workaround,
arch.x86_64, target.android_x86_64: Chromium's SSSE3 adler32 and the
SSE4.2/PCLMUL crc32 paths, selected at run time by cpu_features.c) for the
android/x86_64 shared variant; the global flags come from the pinned Soong
tables; the flags Soong adds in Go code (IMPLICIT below, among them those of
`afdo: true`) are each checked to occur literally in the pinned Soong file
that adds them.  libz has no version script on the platform (its symbol file
only shapes the NDK stubs), so its exports carry no version node, as in
Google's libz.so.  The default system_shared_libs (libc, libm, libdl) and
crt objects of the bionic toolchain are read from the pinned cc/config/bionic.go
and linked from the NDK (stubs and crt objects only).
"""
import argparse,importlib.util,json,os,re,shutil,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/framework/bionic-libz-inputs.lock.json'
spec=importlib.util.spec_from_file_location('bionic_libm_build',ROOT/'scripts/bionic-libm-build.py')
build=importlib.util.module_from_spec(spec);spec.loader.exec_module(build)
require=build.require;sha=build.sha;run=build.run

# Google's prebuilt x86_64 /system/lib64/libz.so (android-16 system image), for comparison only;
# scripts/bionic-libz-compare.py checks this against the file itself.
GOOGLE_EXPORTS=sorted('''__llvm_fs_discriminator__ adler32 adler32_combine adler32_combine64 adler32_z compress compress2 compressBound crc32
crc32_combine crc32_combine64 crc32_combine_gen crc32_combine_gen64 crc32_combine_op crc32_z deflate deflateBound deflateCopy deflateEnd
deflateGetDictionary deflateInit2_ deflateInit_ deflateParams deflatePending deflatePrime deflateReset deflateResetKeep deflateSetDictionary
deflateSetHeader deflateTune deflate_copyright get_crc_table gzbuffer gzclearerr gzclose gzclose_r gzclose_w gzdirect gzdopen gzeof gzerror
gzflush gzfread gzfwrite gzgetc gzgetc_ gzgets gzoffset gzoffset64 gzopen gzopen64 gzprintf gzputc gzputs gzread gzrewind gzseek gzseek64
gzsetparams gztell gztell64 gzungetc gzvprintf gzwrite inflate inflateBack inflateBackEnd inflateBackInit_ inflateCodesUsed inflateCopy
inflateEnd inflateGetDictionary inflateGetHeader inflateInit2_ inflateInit_ inflateMark inflatePrime inflateReset inflateReset2
inflateResetKeep inflateSetDictionary inflateSync inflateSyncPoint inflateUndermine inflateValidate inflate_copyright uncompress uncompress2
zError z_errmsg zlibCompileFlags zlibVersion'''.split())
GOOGLE={'exported_symbols':len(GOOGLE_EXPORTS),'exported_versions':[''],'dt_needed':['libc.so','libm.so','libdl.so'],
        'imports':['__cxa_finalize','__errno','__read_chk','__stack_chk_fail','__vsnprintf_chk','__write_chk','close','free','lseek','malloc',
                   'memchr','memcpy','memmove','memset','open','pthread_once','strerror','strlen','vsnprintf']}

# Flags Soong adds from Go code rather than from Android.bp or the flag tables.
# (flag, pinned Soong file that must contain the literal, why it applies to libz).
IMPLICIT_COMPILE=[
    ('-ftrivial-auto-var-init=zero','build/soong/cc/config/global.go','CommonGlobalCflags default (no AUTO_*_INITIALIZE env)'),
    ('-fPIC','build/soong/cc/library.go','libraries on non-Windows targets'),
    ('-g','build/soong/cc/config/global.go','CommonGlobalCflags default debug level (CLANG_DEFAULT_DEBUG_LEVEL unset); afdo\'s discriminators need debug info, and the installed copy is stripped'),
]
# afdo: true (cc/afdo.go): prepended to the module's local flags, in this final order.
AFDO_COMPILE=['-mllvm','-improved-fs-discriminator=true','-mllvm','-enable-fs-discriminator=true','-funique-internal-linkage-names','-fdebug-info-for-profiling']
AFDO_LINK=['-Wl,-mllvm,-improved-fs-discriminator=true','-Wl,-mllvm,-enable-fs-discriminator=true']
IMPLICIT_AFDO=[(f,'build/soong/cc/afdo.go','afdo: true on a device module (applied with or without a profile)') for f in AFDO_COMPILE+AFDO_LINK if f!='-mllvm']
IMPLICIT_LINK=[
    ('-nostdlib','build/soong/cc/library.go','shared library on the bionic toolchain'),
    ('-Wl,--gc-sections','build/soong/cc/library.go','shared library on the bionic toolchain'),
    ('-shared','build/soong/cc/library.go','shared variant'),
    ('-Wl,-soname,','build/soong/cc/library.go','soname libz.so'),
    ('-Wl,--no-undefined','build/soong/cc/linker.go','allow_undefined_symbols unset'),
    ('-Wl,--pack-dyn-relocs=android+relr','build/soong/cc/linker.go','platform variant (not an SDK build; min_sdk_version apex_inherit applies to APEX variants only)'),
]

# Soong's target triple for device modules without sdk_version: android.FutureApiLevelInt (cc/compiler.go,
# AddTargetFlags).  It matters for libz: zlib.h reports ZLIB_VERSION "1.2.8" below API 28.
FUTURE_API=10000

def bionic_toolchain(src):
    """Default system_shared_libs and the crt objects of a bionic shared library (cc/config/bionic.go)."""
    text=(src/'build/soong/cc/config/bionic.go').read_text()
    libs=re.search(r'bionicDefaultSharedLibraries\s*=\s*\[\]string\{([^}]*)\}',text);crt=re.search(r'bionicCrtBeginSharedLibrary,\s*bionicCrtEndSharedLibrary\s*=\s*\[\]string\{([^}]*)\},\s*\[\]string\{([^}]*)\}',text)
    pad=re.search(r'bionicCrtPadSegmentSharedLibrary\s*=\s*\[\]string\{([^}]*)\}',text);require(libs and crt and pad,'Unexpected cc/config/bionic.go')
    names=lambda body:re.findall(r'"([^"]+)"',body)
    return {'system_shared_libs':names(libs.group(1)),'crt_begin':names(crt.group(1)),'crt_end':names(crt.group(2))+names(pad.group(1))}

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--output',required=True);p.add_argument('--cache',required=True)
    p.add_argument('--work',required=True,help='Scratch directory for sources and objects (keep it outside uploaded directories)')
    p.add_argument('--ndk',help='NDK root; default: the pinned revision (lock toolchain.ndk_revision) under $ANDROID_HOME/ndk')
    p.add_argument('--api',type=int,default=36,help='API level of the NDK stubs and crt objects linked: Android 16\'s (the compiler targets the future level 10000, as Soong does for platform modules)')
    p.add_argument('--arch',choices=sorted(build.ARCHES),default='x86_64')
    p.add_argument('--jobs',type=int,default=os.cpu_count() or 2);a=p.parse_args();target=build.use_arch(a.arch)
    out=Path(a.output).resolve();require(not out.exists() or not any(out.iterdir()),'Output directory must be empty');out.mkdir(parents=True,exist_ok=True)
    work=Path(a.work).resolve();require(not work.exists(),'Work directory exists: '+str(work))
    report={'built':False,'lock':str(LOCK.relative_to(ROOT)),'lock_sha256':sha(LOCK),'target':'%s%d'%(target['triple'],FUTURE_API),'link_api':a.api}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    try:
        # 1. Pinned sources, verified by tree hash before anything reads them.
        src,lock,report['inputs']=build.fetch_sources('bionic-libz',a.cache,work,LOCK)

        # 2. Blueprint: libz with libz_defaults and bionic's bug_24465209_workaround.
        bp=build.Blueprints();bp.load(src/'external/zlib/Android.bp','external/zlib');bp.load(src/'bionic/libc/Android.bp','bionic/libc')
        require(bp.modules['libz'][0]=='cc_library','libz is not a cc_library')
        libz=bp.resolve('libz','shared');lp=libz['properties']
        require(not bp.unresolved_defaults,'Unresolved Blueprint defaults %r'%bp.unresolved_defaults)
        for key in ('whole_static_libs','static_libs','shared_libs','header_libs','version_script','system_shared_libs','ldflags','include_dirs','local_include_dirs'):
            require(key not in lp or (a.arch,key,lp[key])==('arm','ldflags',['-Wl,--hash-style=both']),'Unexpected libz property for android_%s: %s'%(a.arch,key))
        require(lp.get('stl')=='none' and lp.get('afdo') is True,'Unexpected libz stl/afdo')
        # afdo: the fdo_profile "libz" has an arm64 profile only: the x86_64 build gets afdo's flags, no profile.
        # The arm64 build leaves the profile out too (it only steers inlining and layout on real cores), and says so.
        _,pgo=build.parse_blueprint((src/'toolchain/pgo-profiles/sampling/Android.bp').read_text())
        profile=[m for k,m in pgo if k=='fdo_profile' and m.get('name')=='libz'];require(len(profile)==1,'No fdo_profile libz')
        require('profile' not in profile[0] and set(profile[0].get('arch',{}))=={'arm64'},'An AutoFDO profile applies to x86_64 libz: '+json.dumps(profile[0]))
        crt=bionic_toolchain(src)

        # 3. Soong flags from the pinned Go tables, then compilation with the pinned NDK.
        implicit=IMPLICIT_COMPILE+IMPLICIT_AFDO+IMPLICIT_LINK
        f=build.soong_flags(src,implicit,debug=True)
        require('target += strconv.Itoa(android.FutureApiLevelInt)' in (src/'build/soong/cc/compiler.go').read_text(),'Soong\'s platform target API not found')
        tc=build.ndk_toolchain(a.ndk,lock,a.api,FUTURE_API);report['compiler']=tc['report']
        report['blueprint']={'files':['external/zlib/Android.bp','bionic/libc/Android.bp','toolchain/pgo-profiles/sampling/Android.bp'],
                             'modules':None,'unresolved_defaults':[],'afdo_profile':{'fdo_profile':'libz','arch':sorted(profile[0].get('arch',{})),'x86_64_profile':None,'omitted':None if a.arch=='x86_64' else profile[0]['arch'].get(a.arch)},
                             'bionic_toolchain':crt,'version_script':None}
        report['soong_flags']=dict(build.SOONG_FLAGS_NOTE,omitted_debug_only=[],implicit=[{'flag':x,'pinned_source':w,'reason':r} for x,w,r in implicit],afdo_local_cflags=AFDO_COMPILE,afdo_local_ldflags=AFDO_LINK)
        objects,report['blueprint']['modules'],report['compile_commands']=build.compile_modules([libz],src,work,f,tc,a.jobs,AFDO_COMPILE)

        # 4. Link: crt objects + objects + compiler-rt builtins + the NDK stubs of the default system_shared_libs.
        lib=work/'libz.so.unstripped';libdir=tc['libdir'];builtins=tc['builtins']
        link=[tc['clang'],tc['target'],'--sysroot='+str(tc['sysroot'])]+f['ld_global']+['-nostdlib','-Wl,--gc-sections','-shared','-Wl,-soname,libz.so','-Wl,--no-undefined',
              '-Wl,--pack-dyn-relocs=android+relr','-Wl,--exclude-libs,'+builtins.name]+lp.get('ldflags',[])+AFDO_LINK+[libdir/(c+'.o') for c in crt['crt_begin']]+objects+[builtins]+\
             [libdir/(l+'.so') for l in crt['system_shared_libs']]+[libdir/(c+'.o') for c in crt['crt_end']]+['-o',lib]
        run(link,log=work/'link.log');report['link_command']=[str(v) for v in link]
        final=out/'libz.so';run([tc['strip'],'--strip-all','-o',final,lib]);report['strip_command']=[str(tc['strip']),'--strip-all']

        # 5. Inspect the result against Google's libz.so.
        d=build.inspect_library(final,tc['readelf'],out);exported=d['exported'];imported=d['imported']
        require(d['soname']==['libz.so'] and d['needed']==[l+'.so' for l in crt['system_shared_libs']],'Unexpected SONAME/DT_NEEDED')
        versions=sorted(set(d['versions'].values()))
        report.update(output={'file':'libz.so','bytes':final.stat().st_size,'sha256':sha(final),'unstripped_sha256':sha(lib)},
                      soname=d['soname'][0],dt_needed=d['needed'],dynamic_tags=d['tags'],exported_symbol_count=len(exported),exported_symbols=sorted(exported),
                      exported_versions=versions,imported_symbols=sorted(imported),
                      relocation_types=d['types'],relr_present=d['relr'],android_aps2_present=d['aps2'],relocation_types_unsupported_by_loader=d['unsupported'],
                      comparison={'google_prebuilt':GOOGLE,'exports_only_google':sorted(set(GOOGLE_EXPORTS)-exported),'exports_only_ours':sorted(exported-set(GOOGLE_EXPORTS)),
                                  'imports_missing_vs_google':sorted(set(GOOGLE['imports'])-imported),'imports_extra_vs_google':sorted(imported-set(GOOGLE['imports'])),
                                  'dt_needed_equal':d['needed']==GOOGLE['dt_needed'],'version_nodes_equal':versions==GOOGLE['exported_versions']})
        c=report['comparison']
        require(not c['exports_only_google'] and not c['exports_only_ours'],'Exports differ from Google\'s libz.so: %r %r'%(c['exports_only_google'],c['exports_only_ours']))
        require(c['dt_needed_equal'] and c['version_nodes_equal'],'DT_NEEDED or version nodes differ from Google\'s libz.so')
        require(not d['unsupported'],'Relocation types the loader lacks: %r'%d['unsupported'])

        # 6. License text travels with the binary; the exported headers (export_include_dirs) for tests.
        lic=out/'licenses';lic.mkdir();shutil.copyfile(src/'external/zlib/LICENSE',lic/'zlib-LICENSE')
        (out/'include').mkdir()
        for h in ('zlib.h','zconf.h'):shutil.copyfile(src/'external/zlib'/h,out/'include'/h)
        report['headers']=[{'file':'include/'+h,'sha256':sha(out/'include'/h)} for h in ('zlib.h','zconf.h')]
        report['licenses']=[dict(lock['licenses'][0],file='licenses/zlib-LICENSE',sha256=sha(lic/'zlib-LICENSE'))]
        # The pinned output: a deliberate change of source, flags or NDK updates it.
        report['output_pinned']={k:report['output'][k] for k in ('sha256','bytes')}=={k:build.pinned_output(lock)[k] for k in ('sha256','bytes')}
        require(report['output_pinned'],'libz.so %s (%d bytes) is not the pinned %s'%(report['output']['sha256'],report['output']['bytes'],build.pinned_output(lock)['sha256']))
        report['built']=True
    except BaseException as e:report['error']=str(e)[-8000:];raise
    finally:save()
    print(json.dumps({k:report.get(k) for k in ('built','exported_symbol_count','imported_symbols','dt_needed','relocation_types','relocation_types_unsupported_by_loader')}|{'sha256':report.get('output',{}).get('sha256')}))
if __name__=='__main__':main()
