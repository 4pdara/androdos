"""Build the original framework-connectivity JNI (libframework-connectivity-jni) for Windows x64.

android.net.NetworkUtils (framework.jar, the Connectivity module's classes)
loads "framework-connectivity-jni" when ConnectivityManager first needs the
process's network binding (ActivityThread's default-proxy lookup at every app
start, once a connectivity service is published). The engine's loader resolves
it to libframework-connectivity-jni.so beside the engine: a PE DLL exporting
only JNI_OnLoad, as libjavacrypto (scripts/conscrypt-windows-build.py).

Sources are the file-locked snapshot of art/framework/connectivity-inputs.lock.json
(framework-native-sources.py --profile connectivity): the original
framework/jni/android_net_NetworkUtils.cpp and onload.cpp of the Connectivity
module (android-16.0.0_r1), the library's selection checked against the
original framework/Android.bp. art/framework/windows-connectivity-jni.patch:
the native table goes through MAKE_JNI_NATIVE_METHOD (each descriptor checked
against the function type at compile time), bindProcessToNetworkForHostResolution
takes the one argument its Java method ((I)Z) passes, and JNI_OnLoad is declared
JNIEXPORT/JNICALL. The Linux, bionic, libandroid, netd and bpf headers it includes
are Windows stand-ins with the same names (art/framework/windows/connectivity);
what libandroid's multinetwork API and netd answer for an AndroDos app process
is art/framework/windows/connectivity/connectivity_host.cpp. libnativehelper is
the engine's AndroDosNativeHelper.dll; logging uses the original liblog objects
of the core build. A build is not runtime proof.
"""
import argparse,hashlib,json,re,shutil,subprocess,thread_locks
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):return json.loads(p.read_text())
def require(v,m):
    if not v:raise ValueError(m)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['sources','core-build','core-link','java-native','output']:p.add_argument('--'+n,required=True)
    a=p.parse_args()
    sources=Path(a.sources).resolve();build=Path(a.core_build).resolve();core=Path(a.core_link).resolve();native=Path(a.java_native).resolve()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir();runtime=out/'runtime';runtime.mkdir()
    report={'linked':False,'java_executed':False,'production_configuration':False,'sources':[],'builder_sha256':sha(Path(__file__))}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        lock=ROOT/'art/framework/connectivity-inputs.lock.json';s=read(sources/'report.json')
        require(s['verified'] and s['lock_sha256']==sha(lock),'Changed original Connectivity sources')
        for row in read(sources/'source-manifest.json'):
            file=sources/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original Connectivity input')
        report['source_report_sha256']=sha(sources/'report.json')
        b=read(build/'report.json');linked=read(core/'report.json')
        require(b['passed'] and linked['linked'] and linked['build_report_sha256']==sha(build/'report.json'),'Complete original core provenance required')
        admitted={row['file']:row['sha256'] for row in linked['input_objects']}
        n=read(native/'report.json');require(n['linked'],'Linked Java native bundle required')
        for row in n['outputs']:require(sha(native/'runtime'/row['file'])==row['sha256'],'Changed Java native bundle')
        module=sources/'source/packages/modules/Connectivity/framework'
        # The original library's sources (Android.bp, cc_library_shared libframework-connectivity-jni).
        bp=(module/'Android.bp').read_text()
        block=re.search(r'cc_library_shared \{\s*name: "libframework-connectivity-jni",(.*?)\n\}',bp,re.S);require(block,'Missing libframework-connectivity-jni')
        srcs=re.findall(r'"([^"]+)"',re.search(r'\n    srcs: \[(.*?)\]',block.group(1),re.S).group(1))
        require(srcs==['jni/android_net_NetworkUtils.cpp','jni/onload.cpp'],'Original libframework-connectivity-jni selection changed: '+repr(srcs))
        jni=out/'jni';shutil.copytree(module/'jni',jni)
        patch=ROOT/'art/framework/windows-connectivity-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
        require(members==['android_net_NetworkUtils.cpp','onload.cpp'],'Unexpected Connectivity patch members')
        changes=[{'file':name,'original_sha256':sha(jni/name)} for name in members]
        for mode in [['--dry-run'],[]]:
            proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=jni,capture_output=True,text=True,check=True)
            (out/('patch-check.log' if mode else 'patch.log')).write_text(proc.stdout+proc.stderr)
        for row in changes:row['compiled_sha256']=sha(jni/row['file'])
        report['patches']=[{'patch_sha256':sha(patch),'files':changes}]
        toolchain=b['compiler_flags'][:3]
        require(toolchain[1]=='--target=x86_64-w64-windows-gnu' and toolchain[2].startswith('--sysroot='),'Unexpected core toolchain')
        # The stand-in headers first; then the core's view (its runtime ABI, the
        # checked Windows nativehelper macros: ART calls natives in the System V
        # convention and each function is bridged to it); the cflags of the
        # original Android.bp (-Wall, unused parameters allowed).
        host=ROOT/'art/framework/windows/connectivity'
        flags=toolchain+['-I',str(host)]+[f for f in b['compiler_flags'][3:] if not f.startswith('-std=')]
        flags+=['-std=gnu++17','-O2','-DANDRODOS_ART_CRITICAL_JNI','-DWIN32_LEAN_AND_MEAN','-USTATIC_LIB','-fvisibility=hidden',
                '-Wall','-Wno-unused-parameter','-Wno-vla-cxx-extension']
        for directory in [native/'source/libnativehelper/include_jni',native/'source/libnativehelper/include',native/'source/libnativehelper/include_platform_header_only']:
            require(directory.is_dir(),'Missing include directory '+str(directory));flags+=['-I',str(directory)]
        entries=[('jni/'+name,jni/name) for name in ['android_net_NetworkUtils.cpp','onload.cpp']]+[('host/connectivity_host.cpp',host/'connectivity_host.cpp')]
        for name,path in entries:
            target=objects/(name.replace('/','_')+'.o')
            proc=subprocess.run(flags+['-ferror-limit=5','-c',str(path),'-o',str(target)],capture_output=True,text=True,timeout=600)
            target.with_suffix('.log').write_text(proc.stdout+proc.stderr)
            row={'file':name,'source_sha256':sha(path),'exit':proc.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',proc.stderr)[:5]}
            if not proc.returncode:row['object_sha256']=sha(target)
            report['sources'].append(row);save()
            if row['exit']:print(json.dumps(row),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original Connectivity JNI compilation failed')
        support=[]
        for row in read(build/'dex/report.json')['commands']:
            cmd=row['command']
            if '-c' in cmd and '-o' in cmd:
                obj=Path(cmd[cmd.index('-o')+1])
                if obj.name.startswith(('base-','log-')) or obj.name=='fmt.o':
                    require(str(obj) in admitted and sha(obj)==admitted[str(obj)],'Unverified logging support object');support.append(obj)
        require(support,'Missing original liblog closure')
        helper=native/'runtime/AndroDosNativeHelper.dll.a';require(helper.is_file(),'Missing AndroDosNativeHelper import library')
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD required')
        dll=runtime/'libframework-connectivity-jni.so'
        cmd=toolchain+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared',*thread_locks.link_flags(toolchain,out),'-Wl,--gc-sections','-Wl,--dynamicbase,--high-entropy-va,--nxcompat',
             *[str(objects/(name.replace('/','_')+'.o')) for name,_ in entries],*map(str,support),str(helper),'-latomic','-ladvapi32','-o',str(dll)]
        proc=subprocess.run(cmd,capture_output=True,text=True,timeout=300);(out/'link.log').write_text(proc.stdout+proc.stderr);report['link_command']=cmd
        require(proc.returncode==0,'libframework-connectivity-jni link failed: '+proc.stderr[-3500:])
        headers=subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(dll)],text=True);(out/'pe-headers.txt').write_text(headers)
        require('HIGHLOW' not in headers and all(flag in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']),'Unsafe libframework-connectivity-jni image')
        imports=re.findall(r'DLL Name: ([^\r\n]+)',headers)
        require(all(x.lower() in ['kernel32.dll','msvcrt.dll','advapi32.dll','androdosnativehelper.dll'] for x in imports),'Unexpected libframework-connectivity-jni import: '+repr(imports))
        exports=re.search(r'\[Ordinal/Name Pointer\] Table\n(.*?)\n\n',headers,re.S)
        names=re.findall(r'\]\s+(\S+)',exports.group(1)) if exports else []
        require(names==['JNI_OnLoad'],'libframework-connectivity-jni must export only JNI_OnLoad: '+repr(names))
        report.update(linked=True,imports=imports,exports=names,jni_natives=16,output={'file':'runtime/'+dll.name,'bytes':dll.stat().st_size,'sha256':sha(dll)})
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report.get(k) for k in ['linked','jni_natives','output']}))
if __name__=='__main__':main()
