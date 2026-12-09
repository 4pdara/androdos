"""Compare the source-built libc.so and libdl.so with Google's prebuilt ones (CI only).

Google's x86_64 bionic (linker64, libc.so, libm.so, libdl.so, ...) comes from
the official Android 16 emulator system image pinned in
art/framework/bionic-google-reference.lock.json, extracted and SHA-256 checked
as for libm and libz (scripts/bionic-libm-compare.py). It is never shipped,
uploaded or committed.

1. The dynamic interface: every exported symbol of libc.so and libdl.so with
   its version node and symbol type, every import, DT_NEEDED and SONAME must
   equal Google's.
2. Behaviour on Linux: the fixture's C library suite
   (samples/art-resource/jni/fixturelibc.c, built here with the pinned NDK) is
   run by tests/bionic/libc-suite-runner.c under Google's linker64 twice, once
   with Google's libc.so and libdl.so and once with ours: the outputs (the
   result line and every section's full text) must be identical, and the
   result line must equal FIXTURE_LIBC in scripts/framework-windows-tests.py,
   the value the Windows product run requires.
   The same for the native-gaps suite (samples/art-resource/jni/fixturesys.c
   with Android's SQLite: sockets, readiness, record locks, SQLite in WAL mode,
   signal handlers, run by the real Linux kernel): identical under both, and
   equal to FIXTURE_SYS.
3. The %fs and syscall rewrite plan covers every site of libc.so, libdl.so,
   the loader glue and the fixture libraries (scripts/bionic-rewrite-coverage.py).
Results go to google-comparison.json and the build's report.json.
"""
import argparse,hashlib,importlib.util,json,re,shutil,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('bionic_libm_compare',ROOT/'scripts/bionic-libm-compare.py')
compare=importlib.util.module_from_spec(spec);spec.loader.exec_module(compare)
build=compare.build;require=build.require;sha=build.sha
RUNTIME=('linker64','libc.so','libm.so','libdl.so','libdl_android.so','ld-android.so')
SUITE=ROOT/'samples/art-resource/jni/fixturelibc.c';RUNNER=ROOT/'tests/bionic/libc-suite-runner.c'
SUITE_API=35  # the fixture library's target (getrandom, aligned_alloc)

def fixture_expected(name='FIXTURE_LIBC'):
    m=re.search(r"^"+name+r"=\((.*?)\)\n",(ROOT/'scripts/framework-windows-tests.py').read_text(),re.M|re.S)
    require(m,name+' not found in scripts/framework-windows-tests.py');return ''.join(re.findall(r"'([^']*)'",m.group(1)))
SYS_SUITE=ROOT/'samples/art-resource/jni/fixturesys.c'
def build_sys_suite(clang,sqlite_sources,work):
    """libfixturesys.so as the fixture APK builds it (scripts/framework-apk-fixture.py)."""
    spec=importlib.util.spec_from_file_location('apk_fixture',ROOT/'scripts/framework-apk-fixture.py');apk=importlib.util.module_from_spec(spec);spec.loader.exec_module(apk)
    sqlite=apk.sqlite_amalgamation(Path(sqlite_sources).resolve());lib=work/'libfixturesys.so'
    build.run([clang,'--target=x86_64-linux-android%d'%SUITE_API,'-c','-fPIC','-O2',*apk.SQLITE_DEFINES,'-o',work/'sqlite3.o',sqlite/'sqlite3.c'],log=work/'sqlite-compile.log')
    build.run([clang,'--target=x86_64-linux-android%d'%SUITE_API,'-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-I',sqlite,'-o',lib,SYS_SUITE,work/'sqlite3.o'],log=work/'sys-suite-compile.log')
    return lib
def interface(readelf,path):
    exports={};imports=set()
    for line in build.run([readelf,'--dyn-syms','-W',path]).splitlines():
        f=line.split()
        if len(f)<8 or not f[0].rstrip(':').isdigit() or f[4] not in ('GLOBAL','WEAK'):continue
        if f[6]=='UND':imports.add(f[7].split('@')[0])
        else:exports[f[7]]=f[3]
    dyn=build.run([readelf,'--dynamic','-W',path])
    return exports,imports,re.findall(r'\(NEEDED\)\s+Shared library: \[([^\]]+)\]',dyn),re.findall(r'\(SONAME\)\s+Library soname: \[([^\]]+)\]',dyn)

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--libc-build',required=True,help='Output directory of bionic-libc-build.py')
    p.add_argument('--cache',required=True,help='Cache for the extracted, SHA-256 verified reference files (never uploaded)')
    p.add_argument('--work',required=True,help='Scratch directory outside any uploaded directory (it holds copies of Google\'s binaries)')
    p.add_argument('--ndk')
    p.add_argument('--sqlite-sources',required=True,help='framework-native-sources.py --profile sqlite output (the native-gaps suite bundles Android\'s SQLite)')
    a=p.parse_args()
    built=Path(a.libc_build).resolve();cache=Path(a.cache).resolve();work=Path(a.work).resolve()
    require(not work.exists(),'Work directory exists: '+str(work));require(built not in work.parents and work!=built,'The work directory must be outside the build output')
    work.mkdir(parents=True)
    lock=json.loads(compare.LOCK.read_text());report=json.loads((built/'report.json').read_text())
    result={'passed':False,'reference':{k:lock[k] for k in ('package','url','sha1','sha256','files')},'lock_sha256':sha(compare.LOCK)}
    out=built/'google-comparison.json'
    def save():
        out.write_text(json.dumps(result,indent=2)+'\n')
        r=json.loads((built/'report.json').read_text())
        r['google_comparison']={k:result.get(k) for k in ('passed','reference_source','interface','suite','sys_suite','tls','rewrite_coverage','error')}
        r['google_comparison']['details']='google-comparison.json';(built/'report.json').write_text(json.dumps(r,indent=2)+'\n')
    try:
        require(report.get('built') is True,'Unbuilt libc.so')
        for n,row in report['libraries'].items():require(sha(built/n)==row['sha256'],'Changed '+n)
        result['reference_source']=compare.reference(cache,work/'fetch',lock)
        ndk=build.ndk_root(a.ndk,json.loads((ROOT/report['lock']).read_text())['toolchain']['ndk_revision']);tc=ndk/'toolchains/llvm/prebuilt/linux-x86_64'
        readelf=tc/'bin/llvm-readelf'
        # 1. The dynamic interface.
        result['interface']={}
        for name in ('libc.so','libdl.so'):
            ge,gi,gn,gs=interface(readelf,cache/name);oe,oi,on,os_=interface(readelf,built/name)
            row={'google_exported':len(ge),'ours_exported':len(oe),'only_google':sorted(set(ge)-set(oe)),'only_ours':sorted(set(oe)-set(ge)),
                 'type_mismatch':sorted(k for k in set(ge)&set(oe) if ge[k]!=oe[k]),'google_imports':sorted(gi),'ours_imports':sorted(oi),
                 'google_needed':gn,'ours_needed':on,'google_soname':gs,'ours_soname':os_,
                 'google_versions':sorted({k.split('@')[-1] for k in ge if '@' in k}),'ours_versions':sorted({k.split('@')[-1] for k in oe if '@' in k})}
            row['equal']=not row['only_google'] and not row['only_ours'] and not row['type_mismatch'] and gi==oi and gn==on and gs==os_
            result['interface'][name]=row
            require(row['equal'],'%s: the dynamic interface differs from Google\'s: %s'%(name,json.dumps({k:row[k] for k in ('only_google','only_ours','type_mismatch')})[:2000]))
        # 2. The suite under Google's linker64, with Google's libc and with ours.
        lib=work/'libfixturelibc.so';runner=work/'libc-suite-runner'
        build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%SUITE_API,'-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',lib,SUITE],log=work/'suite-compile.log')
        build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%SUITE_API,'-O1','-Wall','-Werror','-fPIE','-pie','-o',runner,RUNNER,'-ldl'],log=work/'runner-compile.log')
        sys_lib=build_sys_suite(tc/'bin/clang',a.sqlite_sources,work)
        tls_lib=work/'libfixturetls.so'
        build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%SUITE_API,'-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',tls_lib,ROOT/'samples/art-resource/jni/fixturetls.c'],log=work/'tls-compile.log')
        outputs={};sys_outputs={};tls_outputs={}
        for label in ('google','ours'):
            d=work/('run-'+label);d.mkdir()
            for n in RUNTIME:shutil.copyfile(cache/n,d/n)
            if label=='ours':
                for n in ('libc.so','libdl.so'):shutil.copyfile(built/n,d/n)
            (d/'linker64').chmod(0o755);storage=work/('storage-'+label);storage.mkdir()
            r=subprocess.run([str(d/'linker64'),str(runner),str(lib),str(storage)],env={'LD_LIBRARY_PATH':str(d),'PATH':'/usr/bin:/bin'},
                             stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=600)
            (work/('suite-%s.stderr'%label)).write_bytes(r.stderr);(work/('suite-%s.txt'%label)).write_bytes(r.stdout)
            require(r.returncode==0,'%s run failed (%d): %s'%(label,r.returncode,r.stderr.decode(errors='replace')[-2000:]))
            outputs[label]=r.stdout.decode('utf-8',errors='replace')
            # The native-gaps suite, from its own storage directory.
            storage=work/('sys-storage-'+label);storage.mkdir()
            r=subprocess.run([str(d/'linker64'),str(runner),str(sys_lib),str(storage),'fixture_sys_text'],env={'LD_LIBRARY_PATH':str(d),'PATH':'/usr/bin:/bin'},
                             stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=600)
            (work/('sys-suite-%s.stderr'%label)).write_bytes(r.stderr);(work/('sys-suite-%s.txt'%label)).write_bytes(r.stdout)
            require(r.returncode==0,'%s native-gaps run failed (%d): %s'%(label,r.returncode,r.stderr.decode(errors='replace')[-2000:]))
            sys_outputs[label]=r.stdout.decode('utf-8',errors='replace')
            r=subprocess.run([str(d/'linker64'),str(runner),str(tls_lib),str(storage),'fixture_tls_text'],env={'LD_LIBRARY_PATH':str(d),'PATH':'/usr/bin:/bin'},
                             stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=600)
            require(r.returncode==0,'%s TLS run failed (%d): %s'%(label,r.returncode,r.stderr.decode(errors='replace')[-2000:]))
            tls_outputs[label]=r.stdout.decode('utf-8',errors='replace')
        g,o=outputs['google'],outputs['ours'];expected=fixture_expected()
        first=lambda t:t.splitlines()[0] if t else ''
        result['suite']={'program':str(SUITE.relative_to(ROOT)),'program_sha256':sha(SUITE),'runner_sha256':sha(RUNNER),'target':'x86_64-linux-android%d'%SUITE_API,
                         'google_result':first(g),'ours_result':first(o),'lines':len(g.splitlines()),'identical':g==o,'expected':'RESULT '+expected,
                         'google_output_sha256':hashlib.sha256(g.encode()).hexdigest(),
                         'differences':[{'line':i,'google':x,'ours':y} for i,(x,y) in enumerate(zip(g.splitlines(),o.splitlines())) if x!=y][:50]}
        (built/'libc-suite-google.txt').write_text(g)
        sg,so=sys_outputs['google'],sys_outputs['ours'];sys_expected=fixture_expected('FIXTURE_SYS')
        result['sys_suite']={'program':str(SYS_SUITE.relative_to(ROOT)),'program_sha256':sha(SYS_SUITE),'google_result':first(sg),'ours_result':first(so),
                             'lines':len(sg.splitlines()),'identical':sg==so,'expected':'RESULT '+sys_expected,'google_output_sha256':hashlib.sha256(sg.encode()).hexdigest(),
                             'differences':[{'line':i,'google':x,'ours':y} for i,(x,y) in enumerate(zip(sg.splitlines(),so.splitlines())) if x!=y][:50]}
        (built/'sys-suite-google.txt').write_text(sg)
        require(g==o,'The suite differs between Google\'s libc.so and ours: %r'%result['suite']['differences'][:5])
        require(first(g)=='RESULT '+expected,'Google\'s libc.so gives %r, not the pinned FIXTURE_LIBC %r'%(first(g),expected))
        result['tls']={'google':first(tls_outputs['google']),'ours':first(tls_outputs['ours']),'expected':'RESULT '+fixture_expected('FIXTURE_TLS')}
        require(sg==so,'The native-gaps suite differs between Google\'s libc.so and ours: %r'%result['sys_suite']['differences'][:5])
        require(result['tls']['google']==result['tls']['ours']==result['tls']['expected'],'The ELF TLS fixture differs: %r'%result['tls'])
        require(first(sg)=='RESULT '+sys_expected,'Google\'s libc.so gives %r for the native-gaps suite, not the pinned FIXTURE_SYS %r'%(first(sg),sys_expected))
        # 3. The rewrite plan covers every %fs and syscall site.
        cov=work/'rewrite-coverage.json'
        build.run([sys.executable,ROOT/'scripts/bionic-rewrite-coverage.py','--objdump',tc/'bin/llvm-objdump','--output',cov,'--work',work/'coverage',
                   built/'libc.so',built/'libdl.so',built/'ld-android.so',lib,sys_lib,tls_lib])
        coverage=json.loads(cov.read_text());shutil.copyfile(cov,built/'rewrite-coverage.json')
        result['rewrite_coverage']={'passed':coverage['passed'],'libraries':[{k:r[k] for k in ('library','fs_by_form','fs_total','objdump_fs','syscalls','syscalls_patchable','objdump_syscalls','starts_compared','complete')} for r in coverage['libraries']]}
        require(coverage['passed'],'Rewrite coverage incomplete')
        result['passed']=True
    except BaseException as e:result['error']=str(e)[-4000:];raise
    finally:save()
    print(json.dumps({k:result.get(k) for k in ('passed',)}|{'suite':result.get('suite',{}).get('google_result')}))
if __name__=='__main__':main()
