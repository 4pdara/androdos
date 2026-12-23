#!/usr/bin/env python3
"""AOSP's own arm64 instruction tests, run by the translator of AndroDosArm.dll (docs/ARM-TRANSLATION.md).

The tests (Berberis, tests/inline_asm_tests) are built with the NDK for arm64 as one static
program and run on x86-64 Linux by tests/arm64/instruction_runner.cpp over the same patched
dynarmic (arm64-translator-build.py --linux). Exactly the failures that
art/windows/arm/instruction-tests.lock.json names are accepted: another failure stops the build,
and so does a named one that passes.
"""
import argparse,importlib.util,io,json,re,subprocess,tarfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/windows/arm/instruction-tests.lock.json'
FLAGS=['--target=aarch64-linux-android29','-march=armv8-a+crypto+lse+crc','-std=c++20','-O1','-w']

def module(name):
    spec=importlib.util.spec_from_file_location(name.replace('-','_'),ROOT/'scripts'/(name+'.py'))
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
translator=module('arm64-translator-build');require=translator.require

def sources(row,cache,work):
    """The pinned directory; googlesource makes its archives anew, so the contents are what is pinned."""
    file=cache/('berberis-tests-%s.tar.gz'%row['commit'][:12])
    if not file.exists():
        import urllib.request
        for attempt in range(4):
            try:
                with urllib.request.urlopen(row['url'],timeout=120) as r:raw=r.read(row['max_bytes']+1)
                break
            except OSError:
                if attempt==3:raise
        require(len(raw)<=row['max_bytes'],'Larger than expected');file.write_bytes(raw)
    members={}
    with tarfile.open(fileobj=io.BytesIO(file.read_bytes()),mode='r:gz') as archive:
        for m in archive:
            require(not m.name.startswith('/') and '..' not in Path(m.name).parts,'Unsafe archive member '+m.name)
            if m.isfile():members[m.name.removeprefix('./')]=(m.mode,archive.extractfile(m).read())
    actual=translator.tree_hash(members);require(actual==row['tree_sha256'],'Contents %s are not the pinned %s'%(actual,row['tree_sha256']))
    for name,(mode,data) in members.items():
        path=work/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--translator',required=True,help='output of arm64-translator-build.py --linux')
    p.add_argument('--cache',required=True);p.add_argument('--work',required=True);p.add_argument('--output',required=True)
    p.add_argument('--ndk');p.add_argument('--jobs',type=int,default=2);a=p.parse_args()
    lock=json.loads(LOCK.read_text());cache=Path(a.cache).resolve();cache.mkdir(parents=True,exist_ok=True)
    work=Path(a.work).resolve();require(not work.exists(),'Work directory exists: '+str(work));(work/'o').mkdir(parents=True)
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True);log=work/'build.log';lib=Path(a.translator).resolve()
    built=json.loads((lib/'report-linux.json').read_text())
    require(built.get('built') and built['lock_sha256']==translator.sha(translator.LOCK),'The translator is not the pinned one')
    sources(lock['tests'],cache,work/'src')
    ndk=module('bionic-libm-build').ndk_root(a.ndk);cxx=ndk/'toolchains/llvm/prebuilt/linux-x86_64/bin/clang++';gtest=ndk/'sources/third_party/googletest'
    units=[gtest/'src/gtest-all.cc',gtest/'src/gtest_main.cc',work/'src/misc_arm64.cc']+sorted((work/'src/comprehensive').rglob('*.cc'))
    # A static program has no text relocations: the literal that the tests load goes beside their code.
    literal=work/'literal.S';literal.write_text((work/'src/get_fp64_literal.S').read_text().replace('.rodata','.text'))
    def compile_one(job):
        i,unit=job;o=work/'o'/('%03d-%s.o'%(i,unit.stem));flags=FLAGS if unit.suffix=='.cc' else [f for f in FLAGS if not f.startswith('-std')]
        # Its asm statements are not volatile: NDK r27's optimizer reads TPIDR_EL0 (to restore it) only after the test changed it.
        if unit.name=='mrs_msr_test.cc':flags=flags+['-O0']
        translator.run([cxx]+flags+['-I',gtest/'include','-I',gtest,'-I',work/'src','-c',unit,'-o',o],log);return o
    with ThreadPoolExecutor(a.jobs) as pool:objects=list(pool.map(compile_one,enumerate(units+[literal])))
    program=work/'tests';translator.run([cxx]+FLAGS[:2]+['-static','-o',program]+objects,log)
    runner=work/'runner'
    # Order for a linker that reads each archive once.
    order=['libdynarmic.a','libfmt.a','libZydis.a','libZycore.a'];libraries=order+[n for n in built['libraries'] if n not in order]
    translator.run(['g++','-std=c++20','-O2','-mcx16','-Wall','-Wextra','-Wno-missing-field-initializers','-Werror','-I',lib/'include',ROOT/'tests/arm64/instruction_runner.cpp']+[lib/n for n in libraries]+['-lpthread','-o',runner],log)
    def run(option):
        try:r=subprocess.run([runner,program,option],capture_output=True,text=True,errors='replace',timeout=120)
        except subprocess.TimeoutExpired:return 'timeout',''
        return r.returncode,r.stdout+r.stderr
    tests=[];suite=''
    for line in run('--gtest_list_tests')[1].splitlines():
        if re.fullmatch(r'[\w/]+\.',line):suite=line
        elif suite and (m:=re.match(r'  ([\w/]+)',line)) and not m[1].startswith('DISABLED_'):tests.append(suite+m[1])
    require(len(tests)==lock['count'],'%d tests, expected %d'%(len(tests),lock['count']))
    def one(test):
        code,text=run('--gtest_filter='+test);passed=code==0 and '[  PASSED  ] 1 test.' in text
        return test,passed,'' if passed else '%s: %s'%(code,next((l for l in text.splitlines() if re.search('insn|Failure|RUNNER',l)),''))
    # Many tests share a process; those that did not say OK there (or came after a crash) run again alone.
    def batch(group):
        passed=set(re.findall(r'^\[       OK \] ([\w./]+)',run('--gtest_filter='+':'.join(group))[1],re.M))
        return [(t,True,'') if t in passed else one(t) for t in group]
    with ThreadPoolExecutor(a.jobs) as pool:results=[r for rows in pool.map(batch,[tests[i:i+60] for i in range(0,len(tests),60)]) for r in rows]
    failed={t:why for t,ok,why in results if not ok};known=set(lock['known_failures'])
    report={'tests':len(tests),'passed':len(tests)-len(failed),'failed':failed,'known_failures':lock['known_failures'],'ok':set(failed)==known}
    (out/'instruction-tests.json').write_text(json.dumps(report,indent=2)+'\n')
    for t,why in failed.items():print(('KNOWN ' if t in known else 'FAIL ')+t+' '+why)
    for t in known-set(failed):print('PASSES NOW, take it off the list: '+t)
    print('AOSP arm64 instruction tests: %d of %d pass'%(report['passed'],report['tests']));require(report['ok'],'The failures are not the known ones')
if __name__=='__main__':main()
