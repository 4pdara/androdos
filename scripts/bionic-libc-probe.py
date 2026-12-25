"""A4 original-libc Windows probe: build it (Linux) and run it (Windows).

`build`: compiles the ELF loader and the bionic runtime
(art/windows/java/app_native.cpp, bionic_runtime.cpp) with the project's MinGW
toolchain (clang++-18 for x86_64-w64-windows-gnu, as the ART runtime build)
into tests/bionic/elf-libc-probe.cpp's executable, builds the fixture's C
library suite (samples/art-resource/jni/fixturelibc.c) with the pinned NDK, and
puts both beside the pinned libc.so, libdl.so and ld-android.so of a
bionic-libc-build.py output; also the native-gaps suite (libfixturesys.so,
samples/art-resource/jni/fixturesys.c with Android's SQLite).

`run`: on Windows, stages those libraries as .\\system\\lib64 of a runtime
directory, runs the probe with ANDRODOS_BIONIC_LIBC=original (and again under
full page heap when asked) and requires the suite's result to equal
FIXTURE_LIBC (what Google's libc.so gives, scripts/bionic-libc-compare.py),
the same result from a second Windows thread, every %fs access and syscall of
libc.so rewritten and no FS base restore; then the native-gaps suite, whose
result must equal FIXTURE_SYS (Google's libc.so under Linux), and the AF_UNIX
sockets as Java's socket table uses them (elf-libc-probe unix-sockets).
"""
import argparse,hashlib,importlib.util,json,os,re,shutil,subprocess,sys,tempfile,thread_locks
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
LIBS=('libc.so','libdl.so','ld-android.so')
def require(v,m):
    if not v:raise RuntimeError(m)
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def expected(name='FIXTURE_LIBC'):
    m=re.search(r"^"+name+r"=\((.*?)\)\n",(ROOT/'scripts/framework-windows-tests.py').read_text(),re.M|re.S)
    return ''.join(re.findall(r"'([^']*)'",m.group(1)))

def math_wrap():
    """The linker's --wrap options for the libm functions app_native.cpp wraps (art-vm-windows-java-build.py)."""
    names=re.search(r"^BIONIC_MATH=\[(.*?)\]",(ROOT/'scripts/art-vm-windows-java-build.py').read_text(),re.M|re.S).group(1)
    return ['-Wl,--wrap='+n for n in re.findall(r"'(\w+)'",names)]
def build(a):
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);libc=Path(a.libc_build).resolve()
    report=json.loads((libc/'report.json').read_text());require(report.get('built') and report.get('output_pinned'),'Unpinned libc build')
    spec=importlib.util.spec_from_file_location('b',ROOT/'scripts/bionic-libm-build.py');b=importlib.util.module_from_spec(spec);spec.loader.exec_module(b)
    ndk=b.ndk_root(a.ndk,json.loads((ROOT/'art/framework/bionic-libc-inputs.lock.json').read_text())['toolchain']['ndk_revision'])
    tc=ndk/'toolchains/llvm/prebuilt/linux-x86_64'
    b.run([tc/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',out/'libfixturelibc.so',ROOT/'samples/art-resource/jni/fixturelibc.c'],log=out/'fixture.log')
    spec=importlib.util.spec_from_file_location('c',ROOT/'scripts/bionic-libc-compare.py');c=importlib.util.module_from_spec(spec);spec.loader.exec_module(c)
    work=out/'sys-build';work.mkdir();shutil.copyfile(c.build_sys_suite(tc/'bin/clang',a.sqlite_sources,work),out/'libfixturesys.so')
    b.run([tc/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',out/'libfixturetls.so',ROOT/'samples/art-resource/jni/fixturetls.c'],log=out/'tls.log')
    b.run([tc/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',out/'libfixturethreads.so',ROOT/'tests/bionic/fixturethreads.c'],log=out/'threads.log')
    jni=out/'jni-include';jni.mkdir();shutil.copyfile(tc/'sysroot/usr/include/jni.h',jni/'jni.h')
    lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD is required (as for the ART runtime build)')
    sources=[ROOT/'art/windows/java/app_native.cpp',ROOT/'art/windows/java/bionic_runtime.cpp',ROOT/'art/windows/java/guest_environment.cpp',ROOT/'art/windows/java/guest_proc.cpp',ROOT/'art/windows/java/guest_arm64.cpp',ROOT/'art/windows/java/guest_arm32.cpp',ROOT/'art/windows/ads/ad_names.cpp',ROOT/'art/windows/sites/site_names.cpp',ROOT/'tests/bionic/elf-libc-probe.cpp',ROOT/'tests/arm32/jni_check.cpp',ROOT/'tests/arm32/ndk_check.cpp']
    # The standard library with threads (mingw's posix variant), as the ART runtime build takes it.
    gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++-posix','-print-file-name=libstdc++.a'],text=True).strip()).parent
    language=['--target=x86_64-w64-windows-gnu','-std=c++20','-nostdinc++',*[v for d in ('include/c++','include/c++/x86_64-w64-mingw32','include/c++/backward') for v in ('-isystem',gcc/d)],'-L',gcc]
    # The first use of a declared lock by several threads (thread_locks.c), linked as into the runtime's modules.
    b.run([a.cxx,'--target=x86_64-w64-windows-gnu','-x','c','-std=gnu11','-O2','-Wall','-Wextra','-Werror','-c','-o',out/'first-locks.o',ROOT/'tests/bionic/first-locks.c'],log=out/'locks.log')
    locks=[out/'first-locks.o',*thread_locks.link_flags([a.cxx,'--target=x86_64-w64-windows-gnu'],out)]
    command=[a.cxx,*language,'-O2','-femulated-tls','-Wall','-Wextra','-I',jni,'-I',ROOT/'art/windows/java',*sources,
             '-fuse-ld='+lld,'-static','-municode',*locks,'-pthread','-lsynchronization','-lws2_32',*math_wrap(),'-o',out/'elf-libc-probe.exe']
    r=subprocess.run([str(c) for c in command],capture_output=True,text=True);(out/'probe-build.log').write_text(r.stdout+r.stderr)
    require(r.returncode==0,'Probe build failed: '+r.stderr[-4000:])
    for n in LIBS:shutil.copyfile(libc/n,out/n)
    # AddressSanitizer with the same toolchain: tried, recorded (see NDK-HOST.md).
    asan=[a.cxx,*language,'-O1','-g','-fsanitize=address','-femulated-tls','-I',jni,'-I',ROOT/'art/windows/java',*sources,
          '-fuse-ld='+lld,'-municode','-pthread','-lsynchronization','-lws2_32',*math_wrap(),'-o',out/'elf-libc-probe-asan.exe']
    r=subprocess.run([str(c) for c in asan],capture_output=True,text=True)
    info={'built':True,'compiler':subprocess.run([a.cxx,'--version'],capture_output=True,text=True).stdout.splitlines()[0],'command':[str(c) for c in command],
          'libraries':{n:sha(out/n) for n in LIBS},'fixture_sha256':sha(out/'libfixturelibc.so'),'expected':expected(),
          'sys_fixture_sha256':sha(out/'libfixturesys.so'),'sys_expected':expected('FIXTURE_SYS'),'tls_expected':expected('FIXTURE_TLS'),
          'asan':{'command':[str(c) for c in asan],'exit':r.returncode,'built':r.returncode==0,'log_tail':(r.stdout+r.stderr)[-3000:]}}
    (out/'probe.json').write_text(json.dumps(info,indent=2)+'\n');print(json.dumps({k:info[k] for k in ('built','compiler')}|{'asan_built':info['asan']['built']}))

def page_heap(exe,on):
    import winreg
    key=r'SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options'+'\\'+exe
    if on:
        with winreg.CreateKey(winreg.HKEY_LOCAL_MACHINE,key) as k:
            winreg.SetValueEx(k,'GlobalFlag',0,winreg.REG_DWORD,0x02000000);winreg.SetValueEx(k,'PageHeapFlags',0,winreg.REG_DWORD,3)
    else:
        try:winreg.DeleteKey(winreg.HKEY_LOCAL_MACHINE,key)
        except OSError:pass

def run(a):
    probe=Path(a.probe).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    info=json.loads((probe/'probe.json').read_text());want=info['expected'];sys_want=info['sys_expected']
    for n in LIBS:require(sha(probe/n)==info['libraries'][n],'Changed '+n)
    report={'passed':False,'expected':want,'sys_expected':sys_want,'runs':[]}
    try:
        # 'relative': the files directory as the engine hands it to apps
        # (ANDROID_DATA=../first, getFilesDir() relative to the working directory).
        runs=[('normal',False,False,'/data/files'),('page-heap',True,False,'/data/files'),('relative',False,False,'../data/files')]
        for label,heap,trace,directory in runs:
            root=Path(tempfile.mkdtemp(prefix='bionic-libc-probe-'));runtime=root/'runtime';lib64=runtime/'system/lib64';lib64.mkdir(parents=True)
            data=root/'data';(data/'files').mkdir(parents=True)
            for n in LIBS:shutil.copyfile(probe/n,lib64/n)
            shutil.copyfile(probe/'libfixturelibc.so',data/'libfixturelibc.so');shutil.copyfile(probe/'elf-libc-probe.exe',root/'elf-libc-probe.exe')
            shutil.copyfile(probe/'libfixturesys.so',data/'libfixturesys.so');shutil.copyfile(probe/'libfixturetls.so',data/'libfixturetls.so');shutil.copyfile(probe/'libfixturethreads.so',data/'libfixturethreads.so')
            env=dict(os.environ,ANDROID_DATA=str(data),ANDRODOS_BIONIC_LIBC='original')
            if trace:env['ANDRODOS_BIONIC_TRACE']='1'
            if heap:page_heap('elf-libc-probe.exe',True)
            try:
                r=subprocess.run([str(root/'elf-libc-probe.exe'),str(data/'libfixturelibc.so'),directory],cwd=runtime,env=env,capture_output=True,timeout=600)
                # The native-gaps suite in a process of its own (sockets, readiness, locks, SQLite, signals).
                rs=subprocess.run([str(root/'elf-libc-probe.exe'),str(data/'libfixturesys.so'),directory,'fixture_sys_text'],cwd=runtime,env=dict(env,FIXTURE_SYS_TRACE='1'),
                                  stdin=subprocess.DEVNULL,capture_output=True,timeout=900)
                rt=subprocess.run([str(root/'elf-libc-probe.exe'),str(data/'libfixturetls.so'),directory,'fixture_tls_text'],cwd=runtime,env=env,
                                  stdin=subprocess.DEVNULL,capture_output=True,timeout=300)
                # The process exits while the native-gaps suite still runs on another thread
                # (sockets, channels and locks open): the exit must be clean.
                rx=subprocess.run([str(root/'elf-libc-probe.exe'),str(data/'libfixturesys.so'),directory,'exit-midway:fixture_sys_text'],cwd=runtime,env=env,
                                  stdin=subprocess.DEVNULL,capture_output=True,timeout=300)
                # The AF_UNIX sockets as libcore's table (Java's LocalSocket) uses them.
                ru=subprocess.run([str(root/'elf-libc-probe.exe'),'unix-sockets',directory],cwd=runtime,env=env,stdin=subprocess.DEVNULL,capture_output=True,timeout=120)
                # Threads that libc.so did not start, as Java's (samples/native/java_threads.h).
                rj=subprocess.run([str(root/'elf-libc-probe.exe'),'java-threads',str(data/'libfixturethreads.so')],cwd=runtime,env=env,stdin=subprocess.DEVNULL,capture_output=True,timeout=300)
            finally:
                if heap:page_heap('elf-libc-probe.exe',False)
            sys_stdout=rs.stdout.decode('utf-8',errors='replace');sys_stderr=rs.stderr.decode('utf-8',errors='replace')
            (out/('%s.sys.stdout.txt'%label)).write_text(sys_stdout,encoding='utf-8');(out/('%s.sys.stderr.txt'%label)).write_text(sys_stderr,encoding='utf-8')
            sys_lines=sys_stderr.splitlines();sys_result=sys_stdout.splitlines()[0] if sys_stdout else ''
            stdout=r.stdout.decode('utf-8',errors='replace');stderr=r.stderr.decode('utf-8',errors='replace')
            (out/('%s.stdout.txt'%label)).write_text(stdout,encoding='utf-8');(out/('%s.stderr.txt'%label)).write_text(stderr,encoding='utf-8')
            lines=stderr.splitlines();result=stdout.splitlines()[0] if stdout else ''
            libc=[l for l in lines if l.startswith('ANDRODOS_APP_NATIVE loaded libc.so ')]
            row={'run':label,'exit':r.returncode,'result':result,'result_equal':result=='RESULT '+want,
                 'second_thread_identical':'PROBE second thread result identical' in stderr,'libc_loaded':libc,
                 'selection':[l for l in lines if l.startswith('ANDRODOS_BIONIC_LIBC=')],
                 'fs_restores':[l for l in lines if l.startswith('ANDRODOS_BIONIC_FS_RESTORE')],
                 'unimplemented':[l for l in lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED')],
                 'options':[l for l in lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_OPTION')],
                 'loaded':[l for l in lines if l.startswith('ANDRODOS_APP_NATIVE loaded ')],'stderr_tail':stderr[-3000:],
                 'sys_exit':rs.returncode,'sys_result':sys_result,'sys_result_equal':sys_result=='RESULT '+sys_want,
                 'sys_second_thread_identical':'PROBE second thread result identical' in sys_stderr,
                 'sys_loaded':[l for l in sys_lines if l.startswith('ANDRODOS_APP_NATIVE loaded ')],
                 'sys_unimplemented':[l for l in sys_lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED')],
                 'sys_options':[l for l in sys_lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_OPTION')],
                 'sys_signals':[l for l in sys_lines if l.startswith('ANDRODOS_BIONIC_SIGNAL')],
                 'sys_fs_restores':[l for l in sys_lines if l.startswith('ANDRODOS_BIONIC_FS_RESTORE')],'sys_stderr_tail':sys_stderr[-3000:],
                 'tls_exit':rt.returncode,'tls_result':(rt.stdout.decode('utf-8',errors='replace').splitlines() or [''])[0],
                 'tls_loaded':[l for l in rt.stderr.decode('utf-8',errors='replace').splitlines() if l.startswith('ANDRODOS_APP_NATIVE loaded libfixturetls.so ')],
                 'tls_second_thread_identical':'PROBE second thread result identical' in rt.stderr.decode('utf-8',errors='replace'),
                 'tls_stderr_tail':rt.stderr.decode('utf-8',errors='replace')[-3000:],
                 'unix_exit':ru.returncode,'unix':ru.stderr.decode('utf-8',errors='replace').splitlines()[-60:],
                 'java_threads_exit':rj.returncode,'java_threads':rj.stderr.decode('utf-8',errors='replace').splitlines()[-40:],
                 'exit_midway':{'exit':rx.returncode,'reached':'PROBE exit midway' in rx.stderr.decode('utf-8',errors='replace'),'stderr_tail':rx.stderr.decode('utf-8',errors='replace')[-1500:]}}
            row['passed']=bool(r.returncode==0 and row['result_equal'] and row['second_thread_identical'] and len(libc)==1 and ' fs_unrewritten=0 ' in libc[0]
                           and ' syscall_traps=0 ' in libc[0] and ' stubbed=0' in libc[0] and not row['fs_restores']
                           and row['selection']==['ANDRODOS_BIONIC_LIBC=original reason=requested']
                           and rs.returncode==0 and row['sys_result_equal'] and row['sys_second_thread_identical'] and not row['sys_fs_restores']
                           and row['sys_loaded'] and all(' fs_unrewritten=0 ' in l and ' stubbed=0' in l for l in row['sys_loaded'])
                           and rt.returncode==0 and row['tls_result']=='RESULT '+info['tls_expected'] and row['tls_second_thread_identical'] and row['tls_loaded']
                           and ru.returncode==0 and rx.returncode==0 and row['exit_midway']['reached']
                           and rj.returncode==0 and 'PROBE java-threads passed' in row['java_threads'] and 'PROBE threads-rest passed' in row['java_threads'] and 'PROBE file-times passed' in row['java_threads'] and 'PROBE first-locks passed' in row['java_threads'])
            report['runs'].append(row);shutil.rmtree(root,ignore_errors=True)
            # A failed normal run is repeated with every system call traced (diagnostics only).
            if label=='normal' and not row['passed']:runs.append(('trace',False,True,'/data/files'))
        report['asan']=info['asan']
        report['passed']=all(r['passed'] for r in report['runs'])
        require(report['passed'],'Probe failed: '+json.dumps([{k:r[k] for k in ('run','exit','result','second_thread_identical','fs_restores','stderr_tail','sys_exit','sys_result','sys_stderr_tail','tls_exit','tls_result','tls_stderr_tail','unix_exit','unix','java_threads_exit','java_threads','exit_midway')} for r in report['runs'] if not r['passed']])[:8000])
    finally:(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps([{k:r[k] for k in ('run','passed','result','sys_result','tls_result')} for r in report['runs']]))

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0]);sub=p.add_subparsers(dest='command',required=True)
    b=sub.add_parser('build');b.add_argument('--libc-build',required=True);b.add_argument('--output',required=True);b.add_argument('--ndk');b.add_argument('--cxx',default='clang++-18')
    b.add_argument('--sqlite-sources',required=True,help='framework-native-sources.py --profile sqlite output')
    r=sub.add_parser('run');r.add_argument('--probe',required=True);r.add_argument('--output',required=True)
    a=p.parse_args();(build if a.command=='build' else run)(a)
if __name__=='__main__':main()
