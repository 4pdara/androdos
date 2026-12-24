"""Build the original Conscrypt JNI (libjavacrypto) with the original BoringSSL for Windows x64.

Conscrypt is Android's platform security provider (SecureRandom, digests,
ciphers, TLS). Its Java classes are in the boot class path (conscrypt.jar);
NativeCryptoJni loads "javacrypto", which the engine's loader resolves to
libjavacrypto.so beside the engine: a PE DLL exporting only JNI_OnLoad.

Sources are the tree-locked snapshot of art/framework/conscrypt-inputs.lock.json
(framework-native-sources.py --profile conscrypt). BoringSSL's libcrypto
(with its bcm module) and libssl are compiled from the lists of the original
sources.bp with the flags of the original Android.bp for the windows target
(OPENSSL_NO_ASM, OPENSSL_SMALL, BORINGSSL_ANDROID_SYSTEM). Conscrypt's JNI
sources are those of the original libjavacrypto (-DJNI_JARJAR_PREFIX=com/android/),
with art/framework/windows-conscrypt-jni.patch: its native table goes through
MAKE_JNI_NATIVE_METHOD (each descriptor checked against the function type at
compile time), the functions that check exposed (LLP64 long, a missing
JNIEnv, an object parameter Java passes as long) are corrected, and two MinGW
definitions are not repeated, and FileDescriptor's field is Android libcore's. Logging uses the original liblog objects of the
core build. A build is not runtime proof.
"""
import argparse,concurrent.futures,hashlib,json,re,shutil,subprocess,thread_locks
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):return json.loads(p.read_text())
def require(v,m):
    if not v:raise ValueError(m)

def sources_bp(text,name):
    block=re.search(r'cc_defaults \{\s*name: "'+re.escape(name)+r'",(.*?)\n\}',text,re.S);require(block,'Missing '+name)
    top=re.search(r'\n    srcs: \[(.*?)\]',block.group(1),re.S);require(top,'Missing sources of '+name)
    return re.findall(r'"([^"]+)"',top.group(1))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['sources','core-build','core-link','java-native','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight compilation workers')
    sources=Path(a.sources).resolve();build=Path(a.core_build).resolve();core=Path(a.core_link).resolve();native=Path(a.java_native).resolve()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir();runtime=out/'runtime';runtime.mkdir()
    report={'linked':False,'java_executed':False,'production_configuration':False,'sources':[],'builder_sha256':sha(Path(__file__))}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        lock=ROOT/'art/framework/conscrypt-inputs.lock.json';s=read(sources/'report.json')
        require(s['verified'] and s['lock_sha256']==sha(lock),'Changed original Conscrypt/BoringSSL sources')
        for row in read(sources/'source-manifest.json'):
            file=sources/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original Conscrypt/BoringSSL input')
        report['source_report_sha256']=sha(sources/'report.json')
        b=read(build/'report.json');linked=read(core/'report.json')
        require(b['passed'] and linked['linked'] and linked['build_report_sha256']==sha(build/'report.json'),'Complete original core provenance required')
        admitted={row['file']:row['sha256'] for row in linked['input_objects']}
        boringssl=sources/'source/external/boringssl'
        conscrypt=out/'conscrypt';shutil.copytree(sources/'source/external/conscrypt',conscrypt)
        patch=ROOT/'art/framework/windows-conscrypt-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
        require(members==['common/src/jni/main/cpp/conscrypt/jniutil.cc','common/src/jni/main/cpp/conscrypt/native_crypto.cc','common/src/jni/main/include/conscrypt/compat.h','common/src/jni/main/include/conscrypt/jniutil.h'],'Unexpected Conscrypt patch members')
        changes=[{'file':name,'original_sha256':sha(conscrypt/name)} for name in members]
        for mode in [['--dry-run'],[]]:
            proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=conscrypt,capture_output=True,text=True,check=True)
            (out/('patch-check.log' if mode else 'patch.log')).write_text(proc.stdout+proc.stderr)
        for row in changes:row['compiled_sha256']=sha(conscrypt/row['file'])
        report['patches']=[{'patch_sha256':sha(patch),'files':changes}]
        bp=(boringssl/'sources.bp').read_text()
        crypto=sources_bp(bp,'libcrypto_bcm_sources')+sources_bp(bp,'libcrypto_sources');ssl=sources_bp(bp,'libssl_sources')
        require(len(crypto)==238 and len(ssl)==38,'Original BoringSSL selection changed')
        jni=['compatibility_close_monitor.cc','jniload.cc','jniutil.cc','native_crypto.cc','netutil.cc']
        require(sorted(x.name for x in (conscrypt/'common/src/jni/main/cpp/conscrypt').glob('*.cc'))==jni,'Original libjavacrypto selection changed')
        # The windows target of Soong (WIN32_LEAN_AND_MEAN: no wincrypt.h,
        # whose X509_NAME macro collides with BoringSSL's type).
        toolchain=b['compiler_flags'][:3]
        require(toolchain[1]=='--target=x86_64-w64-windows-gnu' and toolchain[2].startswith('--sysroot='),'Unexpected core toolchain')
        # boringssl_flags_common/boringssl_flags/boringssl_defaults and the
        # windows target of libcrypto_sources (Android.bp, sources.bp).
        core=b['compiler_flags'];stdlib=sum((['-isystem',core[i+1]] for i,f in enumerate(core) if f=='-isystem'),[])
        require(any('c++' in x for x in stdlib),'Core C++ library include path not found')
        ssl_flags=toolchain+stdlib+['-std=gnu++17','-O2','-I',str(boringssl/'src/include'),'-DWIN32_LEAN_AND_MEAN','-fvisibility=hidden',
            '-DOPENSSL_SMALL','-DBORINGSSL_ANDROID_SYSTEM','-DBORINGSSL_IMPLEMENTATION','-DOPENSSL_NO_ASM','-Wno-unused-parameter']
        # libjavacrypto-defaults and libjavacrypto (platform prefix), with the
        # core's JNI view: ART calls natives with the System V convention, and
        # the checked Windows nativehelper macros bridge each function to it.
        jni_flags=[f for f in b['compiler_flags'] if not f.startswith('-std=')]+['-std=gnu++17','-O2','-DANDRODOS_ART_CRITICAL_JNI','-DWIN32_LEAN_AND_MEAN']
        for directory in [native/'source/libnativehelper/include_jni',native/'source/libnativehelper/include',native/'source/libnativehelper/include_platform_header_only',
                          conscrypt/'common/src/jni/main/include',boringssl/'src/include']:
            require(directory.is_dir(),'Missing include directory '+str(directory));jni_flags+=['-I',str(directory)]
        # libjavacrypto is a shared library: its JNI_OnLoad, not the statically
        # linked JNI_OnLoad_conscrypt the core's STATIC_LIB would select.
        jni_flags+=['-USTATIC_LIB','-fvisibility=hidden','-DJNI_JARJAR_PREFIX=com/android/','-Wno-error']
        entries=[('boringssl/'+n,boringssl/n,ssl_flags) for n in crypto+ssl]+[('conscrypt/'+n,conscrypt/'common/src/jni/main/cpp/conscrypt'/n,jni_flags) for n in jni]
        def compile(entry):
            name,path,options=entry;target=objects/(name.replace('/','_')+'.o')
            cmd=options+['-ferror-limit=5','-c',str(path),'-o',str(target)];proc=subprocess.run(cmd,capture_output=True,text=True,timeout=900)
            target.with_suffix('.log').write_text(proc.stdout+proc.stderr)
            row={'file':name,'source_sha256':sha(path),'exit':proc.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',proc.stderr)[:5]}
            if not proc.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps(row),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original Conscrypt/BoringSSL compilation failed')
        support=[]
        for row in read(build/'dex/report.json')['commands']:
            cmd=row['command']
            if '-c' in cmd and '-o' in cmd:
                obj=Path(cmd[cmd.index('-o')+1])
                if obj.name.startswith(('base-','log-')) or obj.name=='fmt.o':
                    require(str(obj) in admitted and sha(obj)==admitted[str(obj)],'Unverified logging support object');support.append(obj)
        require(support,'Missing original liblog closure')
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD required')
        dll=runtime/'libjavacrypto.so'
        cmd=toolchain+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared',*thread_locks.link_flags(toolchain,out),'-Wl,--gc-sections','-Wl,--dynamicbase,--high-entropy-va,--nxcompat',
             *[str(objects/(name.replace('/','_')+'.o')) for name,_,_ in entries],*map(str,support),'-latomic','-ladvapi32','-lws2_32','-o',str(dll)]
        proc=subprocess.run(cmd,capture_output=True,text=True,timeout=300);(out/'link.log').write_text(proc.stdout+proc.stderr);report['link_command']=cmd
        require(proc.returncode==0,'libjavacrypto link failed: '+proc.stderr[-3500:])
        headers=subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(dll)],text=True);(out/'pe-headers.txt').write_text(headers)
        require('HIGHLOW' not in headers and all(flag in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']),'Unsafe libjavacrypto image')
        imports=re.findall(r'DLL Name: ([^\r\n]+)',headers)
        require(all(x.lower() in ['kernel32.dll','msvcrt.dll','advapi32.dll','ws2_32.dll','bcrypt.dll'] for x in imports),'Unexpected libjavacrypto import: '+repr(imports))
        exports=re.search(r'\[Ordinal/Name Pointer\] Table\n(.*?)\n\n',headers,re.S)
        names=re.findall(r'\]\s+(\S+)',exports.group(1)) if exports else []
        require(names==['JNI_OnLoad'],'libjavacrypto must export only JNI_OnLoad: '+repr(names))
        report.update(linked=True,imports=imports,exports=names,output={'file':'runtime/'+dll.name,'bytes':dll.stat().st_size,'sha256':sha(dll)},
            boringssl_units=len(crypto)+len(ssl),conscrypt_units=len(jni))
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report.get(k) for k in ['linked','boringssl_units','conscrypt_units']}))
if __name__=='__main__':main()
