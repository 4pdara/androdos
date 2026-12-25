#!/usr/bin/env python3
"""Build the Windows-hosted libcore bootstrap; VM/Java execution requires Windows tests."""
import argparse
import concurrent.futures
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import shutil
import thread_locks
import subprocess
import sys

REPO=Path(__file__).resolve().parents[1]
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def require(ok,message):
    if not ok:raise ValueError(message)
def read(path):return json.loads(path.read_text())
def export_def(path,objects,predicate):
    rows={}
    for obj in objects:
        symbols=subprocess.check_output(['x86_64-w64-mingw32-nm','-g','--defined-only',str(obj)],text=True)
        for kind,name in re.findall(r'^\w+ ([TBDR]) (\S+)$',symbols,re.MULTILINE):
            if not name.startswith('.') and predicate(name):rows[name]=kind
    require(rows,'Empty native export profile: '+path.name)
    path.write_text('EXPORTS\n'+''.join('  '+name+(' DATA' if rows[name]!='T' else '')+'\n' for name in sorted(rows)))
    return path

# The libm functions java.lang.Math (Math.c) and ART's math entry points call (app_native.cpp's list).
BIONIC_MATH=['sin','cos','tan','asin','acos','atan','atan2','exp','expm1','log','log10','log1p','pow','cbrt','hypot','sinh','cosh','tanh','nextafter']

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for option in ['build','core-link','snapshot','extra-snapshot','java-build','output']:parser.add_argument('--'+option,required=True)
    parser.add_argument('--jobs',type=int,default=3)
    parser.add_argument('--compiler',help='A6 M-c: art-compiler-windows-build.py output; links ART\'s JIT compiler into the app runtime')
    args=parser.parse_args();require(1<=args.jobs<=8,'Use one to eight compilation workers')
    # Emulated TLS (winpthreads keys) can free a thread_local's storage before
    # its destructor runs at thread exit: AndroDos's own thread_locals must be
    # trivially destructible (a std::string one corrupted the heap).
    import re as _re
    bad=[f'{f.relative_to(REPO)}:{n}' for f in sorted((REPO/'art/windows').rglob('*.cpp')) if 'research' not in f.parts
         for n,line in enumerate(f.read_text(errors='replace').splitlines(),1)
         if _re.search(r'\bthread_local\s+(?:static\s+)?(?:const\s+)?std::(?:string|wstring|vector|map|unordered_map|set|unordered_set|deque|list|unique_ptr|shared_ptr|function|optional<std::string)',line)]
    require(not bad,'thread_local with a non-trivial destructor: '+', '.join(bad))
    build=Path(args.build).resolve();core=Path(args.core_link).resolve();out=Path(args.output).resolve()
    out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir();runtime=out/'runtime';runtime.mkdir()
    result={'linked':False,'art_vm_created':False,'java_executed':False,'production_configuration':False,
            'sources':[],'commands':[],'patches':[],'builder_sha256':digest(Path(__file__)),
            'vm_abi_header_sha256':digest(REPO/'engine/include/vm_abi.h'),'jit_compiler':{'linked':False}}
    def save():(out/'report.json').write_text(json.dumps(result,indent=2)+'\n')
    def run(command,log):
        completed=subprocess.run(list(map(str,command)),capture_output=True,text=True,timeout=240)
        log.write(completed.stdout+completed.stderr);log.flush()
        result['commands'].append({'command':list(map(str,command)),'exit':completed.returncode})
        require(completed.returncode==0,'Native command failed: '+completed.stderr[-5000:])
        return completed.stdout
    save()
    try:
        report=read(build/'report.json');linked=read(core/'report.json')
        require(report['passed'] and report['compiled']==245 and report['failed']==0 and
                report['collector']=='SS' and report['build_profile']=='windows-interpreter','Complete Windows SS profile required')
        require(linked['linked'] and linked['build_report_sha256']==digest(build/'report.json'),'Core link provenance mismatch')
        for row in linked['outputs']:
            require(digest(core/row['file'])==row['sha256'],'Changed original ART DLL output')
        require(linked.get('input_objects'),'Core linker must record all input object hashes')
        for row in linked['input_objects']:
            require(digest(Path(row['file']))==row['sha256'],'Changed original ART link input: '+row['file'])
        result['core_link_report_sha256']=digest(core/'report.json')
        spec=importlib.util.spec_from_file_location('windows_bootstrap_host',REPO/'scripts/art-vm-build.py')
        host=importlib.util.module_from_spec(spec);spec.loader.exec_module(host)
        manifest_lock=read(REPO/'art/vm/manifest-lock.json')
        base_rows,_=host.snapshot(Path(args.snapshot).resolve(),manifest_lock['base'])
        extra_rows,_=host.snapshot(Path(args.extra_snapshot).resolve(),manifest_lock['extra'])
        base=build/'dex/source';extra=build/'extra/source'
        expected={row['file'].removeprefix('source/'):row['sha256'] for row in base_rows}
        foundation=read(build/'dex/report.json')
        for group in [foundation['patches'],report['patches'],report['security_backports'],report['link_patches'],report['interpreter_patches'],report['aot_patches'],report['compiled_patches'],report['image_patches'],report['jit_patches'],report['memory_patches']]:
            for row in group:expected[row['file']]=row.get('compiled_sha256',row.get('patched_sha256'))
        for root,rows in [(base,[{'file':k,'sha256':v} for k,v in expected.items()]),
                          (extra,[{'file':row['file'].removeprefix('source/'),'sha256':row['sha256']} for row in extra_rows])]:
            for row in rows:require(digest(host.regular(root,row['file']))==row['sha256'],'Changed private original source: '+row['file'])
        result['verified_private_source_files']=len(expected)+len(extra_rows)
        private=out/'source';private.mkdir()
        for name,root in [('libnativehelper',base),('art/openjdkjvm',base),('libcore',extra),('external/icu/jni',extra)]:
            shutil.copytree(root/name,private/name)
        patch=REPO/'art/windows/java/native-bootstrap.patch'
        members=re.findall(r'^diff --git a/(\S+) b/\1$',patch.read_text(),re.MULTILINE)
        require(members and len(set(members))==len(members),'Invalid native bootstrap patch members')
        for name in members:
            require(name.startswith(('libnativehelper/','libcore/','art/openjdkjvm/','external/icu/jni/')) and
                    '..' not in Path(name).parts,'Invalid native bootstrap patch path')
            result['patches'].append({'file':name,'original_sha256':digest(host.regular(private,name))})
        with (out/'patch.log').open('w') as log:
            for options in [['--dry-run'],[]]:
                command=['patch','--batch','--fuzz=0','-p1',*options,'-i',str(patch)]
                completed=subprocess.run(command,cwd=private,capture_output=True,text=True,check=True)
                log.write(completed.stdout+completed.stderr)
        for row in result['patches']:row['compiled_sha256']=digest(private/row['file'])
        result['patch_sha256']=digest(patch)
        # Retain every constant from the original Linux x64 hosted ART profile.
        # These are a compatibility vocabulary, not host Win32 syscall numbers.
        # Supported Windows services translate them explicitly; others stay absent.
        constants_source=private/'libcore/luni/src/main/native/android_system_OsConstants.cpp'
        constants=constants_source.read_text().split('static JNINativeMethod gMethods')[0]
        constants=constants.replace('#include <sys/capability.h>', '#include <linux/capability.h>')
        constants=re.sub(r'#include <nativehelper/[^>]+>', '', constants)
        constants=constants.replace('#include "Portability.h"', '#include <sys/statvfs.h>\n#include <linux/vm_sockets.h>\n#include <cstdio>')
        start=constants.index('static void initConstant('); end=constants.index('static void OsConstants_initConstants(',start)
        constants=constants[:start]+('using JNIEnv=void; using jclass=void*;\n'
            'static void initConstant(JNIEnv*,jclass,const char* name,int value) {'
            'std::printf("ADR_OS_CONSTANT(%s, %d)\\n",name,value); }\n')+constants[end:]
        constants+='\nint main(){OsConstants_initConstants(nullptr,nullptr); }\n'
        generated=out/'generated';generated.mkdir()
        generator=generated/'os-constants.cpp';generator.write_text(constants)
        with (out/'constants.log').open('w') as log:
            run(['g++','-std=c++17',generator,'-o',generated/'os-constants'],log)
            table=run([generated/'os-constants'],log)
        rows=re.findall(r'^ADR_OS_CONSTANT\((\w+), (-?\d+)\)$',table,re.MULTILINE)
        require(len(rows)==568 and len(set(n for n,_ in rows))==568,'Original OS constant coverage changed')
        # The numbers Android's own C library has, where glibc's differ: apps pass
        # them to native code, and compare results with them.
        bionic_path=REPO/'art/windows/java/os-constants-bionic.inc'
        bionic=dict(re.findall(r'^ADR_OS_CONSTANT\((\w+), (-?\d+)\)$',bionic_path.read_text(),re.MULTILINE))
        require(len(bionic)==109 and set(bionic)<=set(n for n,_ in rows),'Bionic constants not in the original table')
        table=''.join(f'ADR_OS_CONSTANT({n}, {bionic.get(n,v)})\n' for n,v in rows)
        table_path=generated/'os-constants.inc';table_path.write_text(table)
        result['os_constants']={'profile':'original Linux x64 hosted libcore compatibility values, with bionic\'s numbers where they differ',
            'count':len(rows),'original_source_sha256':digest(constants_source),'bionic_sha256':digest(bionic_path),
            'generator_sha256':digest(generator),'table_sha256':digest(table_path)}
        profile_path=REPO/'art/windows/java/source-profile.json';profile=read(profile_path)
        require(profile['art_commit']==report['art_commit'],'Native profile ART version mismatch')
        result['source_profile_sha256']=digest(profile_path);result['unsupported']=profile['unsupported']
        flags=report['compiler_flags'];icu=extra/'external/icu/icu4c/source'
        directories=[generated,private/'libnativehelper/include_jni',private/'libnativehelper/include',
                     private/'libnativehelper/include_platform_header_only',private/'libcore/luni/src/main/native',
                     private/'libcore/ojluni/src/main/native',icu/'common',icu/'i18n',icu/'stubdata',
                     extra/'external/boringssl/src/include',extra/'external/fdlibm',base/'system/core/libcutils/include']
        native_flags=flags[:3]+sum((['-I',str(p)] for p in directories),[])+flags[3:]+['-DU_STATIC_IMPLEMENTATION']
        roots={'private':private,'extra':extra,'aosp':base,'repository':REPO}
        entries=[]
        for module,rows in profile['modules'].items():
            for row in rows:
                path=host.regular(roots[row['root']],row['file']);options=native_flags
                if module=='javacore' and path.name!='org_apache_harmony_xml_ExpatParser.cpp':options=options[:3]+['-I',str(extra/'external/icu/libicu/ndk_headers')]+options[3:]
                if module=='fdlibm':options=options+['-D_IEEE_LIBM','-D__LITTLE_ENDIAN']
                # org.xml.sax/XmlPullParser over the original Expat, java.math.BigInteger over the original
                # BoringSSL (the units of libcrypto NativeBN reaches), each with its Android.bp's Windows flags.
                if module=='expat':options=options[:3]+['-I',str(extra/'external/expat')]+options[3:]+['-DHAVE_EXPAT_CONFIG_H','-DXML_STATIC','-UWIN32_LEAN_AND_MEAN','-include','stdio.h']
                if path.name=='org_apache_harmony_xml_ExpatParser.cpp':options=options+['-I',str(extra/'external/expat/expat/lib'),'-DXML_STATIC']
                if module=='crypto':options=flags[:3]+sum((['-isystem',flags[i+1]] for i,f in enumerate(flags) if f=='-isystem'),[])+[
                    '-std=gnu++17','-O2','-ffunction-sections','-fdata-sections','-fvisibility=hidden','-I',str(extra/'external/boringssl/src/include'),
                    '-DWIN32_LEAN_AND_MEAN','-DOPENSSL_SMALL','-DBORINGSSL_ANDROID_SYSTEM','-DBORINGSSL_IMPLEMENTATION','-DOPENSSL_NO_ASM']
                entries.append((module+'/'+path.name,path,options))
        names=sorted(['common/'+p.name for p in (icu/'common').glob('*.cpp')]+
                     ['i18n/'+p.name for p in (icu/'i18n').glob('*.cpp')]+['stubdata/stubdata.cpp'])
        require(len(names)==profile['icu_implementation']['files'] and
                hashlib.sha256(json.dumps(names,separators=(',',':')).encode()).hexdigest()==profile['icu_implementation']['paths_sha256'],
                'Original ICU source selection changed')
        icu_flags=native_flags+['-DU_COMMON_IMPLEMENTATION','-DU_I18N_IMPLEMENTATION','-DUCONFIG_USE_ML_PHRASE_BREAKING=1']
        entries += [('icu/'+name,icu/name,icu_flags) for name in names]
        entries.append(('icu/shim.cpp',extra/'external/icu/libicu/src/shim.cpp',
                        icu_flags+['-DU_SHOW_CPLUSPLUS_API=0','-DU_SHOW_CPLUSPLUS_HEADER_API=0']))
        entries += [('vm/OpenjdkJvm.cc',private/'art/openjdkjvm/OpenjdkJvm.cc',native_flags),
                    ('vm/vm_test.cpp',REPO/'art/windows/java/vm_test.cpp',native_flags),
                    ('vm/compiled_test.cpp',REPO/'art/windows/java/compiled_test.cpp',native_flags),  # A6 M1/M-a
                    ('vm/compiled_introspect.cpp',REPO/'art/windows/java/compiled_introspect.cpp',native_flags),
                    ('vm/framework_probe.cpp',REPO/'art/windows/java/framework_probe.cpp',native_flags),
                    ('vm/framework_services.cpp',REPO/'art/windows/java/framework_services.cpp',native_flags),
                    ('vm/framework_queue.cpp',REPO/'art/windows/java/framework_queue.cpp',native_flags),
                    ('vm/framework_binder.cpp',REPO/'art/windows/java/framework_binder.cpp',native_flags),
                    ('vm/framework_activity.cpp',REPO/'art/windows/java/framework_activity.cpp',native_flags),
                    ('vm/framework_trace.cpp',REPO/'art/windows/java/framework_trace.cpp',native_flags),
                    ('vm/framework_process.cpp',REPO/'art/windows/java/framework_process.cpp',native_flags),  # Process's /proc readers, SecurityLog
                    ('vm/framework_libcore.cpp',REPO/'art/windows/java/framework_libcore.cpp',native_flags),  # java.util.prefs, System.console, absent NIO parts
                    ('vm/framework_shared_memory.cpp',REPO/'art/windows/java/framework_shared_memory.cpp',native_flags),
                    ('vm/framework_display.cpp',REPO/'art/windows/java/framework_display.cpp',native_flags),
                    ('vm/framework_surface.cpp',REPO/'art/windows/java/framework_surface.cpp',native_flags),
                    ('vm/framework_parcel.cpp',REPO/'art/windows/java/framework_parcel.cpp',native_flags),
                    ('vm/framework_motion.cpp',REPO/'art/windows/java/framework_motion.cpp',native_flags),
                    ('vm/framework_keys.cpp',REPO/'art/windows/java/framework_keys.cpp',native_flags),
                    ('vm/framework_keystore.cpp',REPO/'art/windows/java/framework_keystore.cpp',native_flags),
                    ('vm/framework_file_pick.cpp',REPO/'art/windows/java/framework_file_pick.cpp',native_flags),  # Windows' Open dialog through the engine
                    ('vm/framework_desktop.cpp',REPO/'art/windows/java/framework_desktop.cpp',native_flags),  # links and Save dialogs through the engine
                    ('vm/framework_location.cpp',REPO/'art/windows/java/framework_location.cpp',native_flags),  # the PC's location through the engine
                    ('vm/framework_bluetooth.cpp',REPO/'art/windows/java/framework_bluetooth.cpp',native_flags),  # the PC's Bluetooth through the engine
                    ('vm/framework_network.cpp',REPO/'art/windows/java/framework_network.cpp',native_flags),  # the PC's network for ConnectivityManager
                    ('vm/framework_proxy.cpp',REPO/'art/windows/java/framework_proxy.cpp',native_flags),  # the PC's proxy for apps
                    ('vm/framework_velocity.cpp',REPO/'art/windows/java/framework_velocity.cpp',native_flags),
                    ('vm/framework_fileobserver.cpp',REPO/'art/windows/java/framework_fileobserver.cpp',native_flags),
                    ('vm/framework_input.cpp',REPO/'art/windows/java/framework_input.cpp',native_flags),
                    ('vm/framework_native_activity.cpp',REPO/'art/windows/java/framework_native_activity.cpp',native_flags),  # NativeActivity, InputQueue and libandroid's input and sensors
                    ('vm/framework_webview.cpp',REPO/'art/windows/java/framework_webview.cpp',native_flags),  # A7 WebView loader and provider natives
                    ('vm/app_native.cpp',REPO/'art/windows/java/app_native.cpp',native_flags),  # A4: app ELF libraries
                    ('vm/ndk_android.cpp',REPO/'art/windows/java/ndk_android.cpp',native_flags),  # libandroid's functions outside app_native.cpp
                    ('vm/ndk_net.cpp',REPO/'art/windows/java/ndk_net.cpp',native_flags),  # libandroid's multinetwork API
                    ('vm/ndk_log.cpp',REPO/'art/windows/java/ndk_log.cpp',native_flags),  # liblog, libsync, libnativehelper
                    ('vm/ndk_buffer.cpp',REPO/'art/windows/java/ndk_buffer.cpp',native_flags),  # AHardwareBuffer, HardwareBuffer
                    ('vm/ndk_surface_control.cpp',REPO/'art/windows/java/ndk_surface_control.cpp',native_flags),  # ASurfaceControl, ASurfaceTransaction
                    ('vm/bionic_runtime.cpp',REPO/'art/windows/java/bionic_runtime.cpp',native_flags),  # A4: the original libc's system call layer
                    ('vm/ad_names.cpp',REPO/'art/windows/ads/ad_names.cpp',native_flags),  # ad servers that an app does not find (docs/ADS.md)
                    ('vm/site_names.cpp',REPO/'art/windows/sites/site_names.cpp',native_flags),  # sites of the kinds that the user has blocked (docs/SITES.md)
                    ('vm/guest_proc.cpp',REPO/'art/windows/java/guest_proc.cpp',native_flags),  # /proc/self/maps, status, cpuinfo...
                    ('vm/device_time_zone.cpp',REPO/'art/windows/java/device_time_zone.cpp',native_flags),  # persist.sys.timezone
                    ('vm/guest_arm64.cpp',REPO/'art/windows/java/guest_arm64.cpp',native_flags),  # arm64-v8a apps: calls to and from translated code
                    ('vm/guest_arm32.cpp',REPO/'art/windows/java/guest_arm32.cpp',native_flags),  # 32-bit ARM apps
                    ('vm/guest_environment.cpp',REPO/'art/windows/java/guest_environment.cpp',native_flags)]  # the app's environment (Java and native)
        require(len(entries)==len({name for name,_,_ in entries}),'Duplicate native compilation unit')
        def compile_one(entry):
            name,path,options=entry
            if path.suffix=='.c':options=[f for f in options if not f.startswith('-std=') and f!='-fsized-deallocation']+['-x','c','-std=gnu11']
            target=objects/(name.replace('/','_')+'.o');command=options+['-ferror-limit=5','-c',str(path),'-o',str(target)]
            completed=subprocess.run(command,capture_output=True,text=True,timeout=240)
            target.with_suffix('.log').write_text(completed.stdout+completed.stderr)
            row={'file':name,'source_sha256':digest(path),'command':command,'exit':completed.returncode,
                 'log':str(target.with_suffix('.log').relative_to(out))}
            if completed.returncode==0:row['object_sha256']=digest(target)
            else:row['errors']=re.findall(r'(?:fatal )?error: (.*)',completed.stderr)[:5]
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for row in pool.map(compile_one,entries):
                result['sources'].append(row);save()
                if row['exit']:print(json.dumps(row),flush=True)
        require(all(row['exit']==0 for row in result['sources']),'Original Java native source compilation failed')
        result['compiled']=len(entries)
        def objects_for(prefix):return [objects/(row['file'].replace('/','_')+'.o') for row in result['sources'] if row['file'].startswith(prefix)]
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD required for safe native PE TLS')
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        locks=thread_locks.link_flags(flags[:3],out)  # winpthreads' first use of a lock, in each module
        link=flags[:3]+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared']+locks
        # java.lang.Math and ART's math entry points over the original libm.so (app_native.cpp,
        # "Java's Math over libm"): the VM's references and libopenjdk's (Math.c) go to __wrap_*.
        math_wrap=['-Wl,--wrap='+name for name in BIONIC_MATH]
        with (out/'link.log').open('w') as log:
            vm_objects=objects_for('vm/')
            vmdef=export_def(out/'vm-exports.def',vm_objects,lambda n:n.startswith(('JVM_','jio_','AndroDosArtVm')))
            with vmdef.open('a') as f:
                for name in ['JNI_CreateJavaVM','JNI_GetCreatedJavaVMs','JNI_GetDefaultJavaVMInitArgs',
                             '_ZN3art7windows19InitializeThreadTlsEv','_ZN3art7windows16CurrentArtThreadEv','_ZN3art7windows19SetCurrentArtThreadEPv']:
                    f.write('  '+name+'\n')
                for name in BIONIC_MATH:f.write('  __wrap_'+name+'\n')
            command=next(row['command'][:] for row in linked['commands'] if row['command'][-1].endswith('/AndroDosArtVm.dll'))
            command.remove('-Wl,--export-all-symbols')
            if args.compiler:
                # A6 M-c: ART's JIT compiler in the app runtime, as libart links
                # libart-compiler on Android: the very objects dex2oat.exe links
                # (built from this runtime build, hashes checked), the disassembler
                # they refer to and jit_factory.cpp, which registers jit_create().
                # The compiler carries the whole intrinsics.cc, so the runtime's
                # extracted operator<<(Intrinsics) is left out.
                compiler=Path(args.compiler).resolve();creport=read(compiler/'report.json')
                require(creport['passed'] and creport['runtime_build_report_sha256']==digest(build/'report.json') and
                        creport['runtime_link_report_sha256']==digest(core/'report.json'),'The JIT compiler does not belong to this runtime build')
                require(creport['layout']['equal'] and creport['thread_register']['oat_value']=='windows-teb-tls-slot-63','Compiler layout or thread register mismatch')
                jit_objects=[]
                for row in creport['jit_link']['objects']:
                    path=compiler/'objects'/row['object'];require(digest(path)==row['sha256'],'Changed JIT compiler object: '+row['file'])
                    jit_objects.append(path)
                require(any(row['file']=='windows/jit_factory.cpp' for row in creport['jit_link']['objects']) and
                        any(row['file']=='art/compiler/jit/jit_compiler.cc' for row in creport['jit_link']['objects']),'Incomplete JIT compiler link set')
                stream=[x for x in command if x.endswith('/generated_original-intrinsics-stream.cc.o')];require(len(stream)==1,'Runtime intrinsics formatter not found')
                command.remove(stream[0]);command[-2:-2]=list(map(str,jit_objects))
                result['jit_compiler']={'compiler_report_sha256':digest(compiler/'report.json'),'groups':creport['jit_link']['groups'],
                                        'objects':len(jit_objects),'linked':True}
            command=[('-Wl,--out-implib,'+str(runtime/'AndroDosArtVm.dll.a')) if x.startswith('-Wl,--out-implib,') else x for x in command]
            command[-1]=str(runtime/'AndroDosArtVm.dll');command[-2:-2]=list(map(str,vm_objects+[vmdef]))+['-luser32','-lgdi32','-ldnsapi']+math_wrap+locks;run(command,log)  # window presentation (A2)
            shutil.copyfile(core/'AndroDos.ArtPalette.System.dll',runtime/'AndroDos.ArtPalette.System.dll')
            icu_objects=objects_for('icu/')
            icudef=export_def(out/'icu-exports.def',icu_objects,
                lambda n:(not n.startswith('_Z') and not n.startswith('__')) or
                         ('icu_76' in n and not re.match(r'_Z(?:NK?|TV|TI|TS)?St',n)))
            run(link+['-Wl,--out-implib,'+str(runtime/'AndroDosIcu.dll.a'),*map(str,icu_objects),str(icudef),
                      '-latomic','-ladvapi32','-o',str(runtime/'AndroDosIcu.dll')],log)
            support=[]
            for row in foundation['commands']:
                c=row['command']
                if '-c' in c and '-o' in c:
                    path=Path(c[c.index('-o')+1])
                    if path.name.startswith(('base-','log-')) or path.name=='fmt.o':support.append(path)
            helper=runtime/'AndroDosNativeHelper.dll';helperlib=runtime/'AndroDosNativeHelper.dll.a'
            helperdef=export_def(out/'helper-exports.def',objects_for('helper/'),lambda n:not n.startswith('_Z'))
            run(link+['-Wl,--out-implib,'+str(helperlib),*map(str,objects_for('helper/')+support),str(helperdef),'-lws2_32','-o',str(helper)],log)
            for filename,prefix in [('libicu_jni.so','icu_jni/'),('libjavacore.so','javacore/'),('libopenjdk.so','openjdk/')]:
                inputs=objects_for(prefix)+(objects_for('fdlibm/') if prefix=='openjdk/' else [])+(objects_for('expat/')+objects_for('crypto/') if prefix=='javacore/' else [])
                # AndroDosGuest*: libcore descriptor access for native media code (owned_files.cpp).
                exports=export_def(out/(filename+'.def'),inputs,lambda n:n.startswith(('JNI_OnLoad','JNI_OnUnload','Java_','AndroDosGuest')))
                imports=[runtime/'AndroDosArtVm.dll.a'] if prefix=='openjdk/' else []
                run(link+(math_wrap if prefix=='openjdk/' else ['-Wl,--gc-sections'])+[*map(str,inputs+support+[helperlib,runtime/'AndroDosIcu.dll.a']+imports+[exports]),
                          str(Path(flags[2].split('=',1)[1])/'lib/libz.a'),'-lws2_32','-o',str(runtime/filename)],log)
            result['system_imports']={}
            native_symbols=[]
            for path in list(runtime.glob('*.dll'))+list(runtime.glob('*.so')):
                headers=run(['x86_64-w64-mingw32-objdump','-p',str(path)],log)
                require('HIGHLOW' not in headers and all(flag in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']),
                        'Unsafe relocations or missing ASLR/NX: '+path.name)
                result['system_imports'][path.name]=re.findall(r'DLL Name: ([^\r\n]+)',headers)
                if path.name in ['AndroDosArtVm.dll','libjavacore.so','libopenjdk.so']:
                    image_base=int(re.search(r'\bImageBase\s+([0-9a-fA-F]+)',headers).group(1),16)
                    symbols=subprocess.check_output(['x86_64-w64-mingw32-nm','-n','-C','--defined-only',str(path)],text=True)
                    native_symbols.append({'module':path.name,'sha256':digest(path),'image_base':image_base,'code':[{'rva':int(address,16)-image_base,'name':name} for address,name in re.findall(r'^([0-9a-fA-F]+) [Tt] (.+)$',symbols,re.M) if int(address,16)>=image_base]})
            symbols_path=out/'native-symbols.json';symbols_path.write_text(json.dumps(native_symbols,indent=2)+'\n')
            result['native_symbols_sha256']=digest(symbols_path)
        java_root=Path(args.java_build).resolve();java_report,jars,_=host.java_inputs(java_root)
        (runtime/'boot').mkdir();(runtime/'icu').mkdir()
        for row in jars:shutil.copyfile(java_root/row['file'],runtime/'boot'/(row['name']+'.jar'))
        shutil.copyfile(extra/'external/icu/icu4c/source/stubdata/icudt76l.dat',runtime/'icu/icudt76l.dat')
        result['java_build_report_sha256']=digest(java_root/'java-build-report.json')
        result['outputs']=[{'file':path.relative_to(runtime).as_posix(),'bytes':path.stat().st_size,'sha256':digest(path)}
                           for path in sorted(runtime.rglob('*')) if path.is_file() and path.suffix!='.a']
        result['linked']=True
    except BaseException as error:result['error']=str(error);raise
    finally:save()
    print(json.dumps({key:result[key] for key in ['linked','compiled','art_vm_created','java_executed']}))

if __name__=='__main__':main()
