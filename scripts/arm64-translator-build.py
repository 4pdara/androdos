#!/usr/bin/env python3
"""Builds AndroDosArm.dll: arm64-v8a and armeabi-v7a guest code on x86-64 Windows (docs/ARM-TRANSLATION.md).

dynarmic (0BSD) and its bundled dependencies, and the Boost headers it includes, are fetched as
the archives GitHub makes of pinned commits (art/windows/arm/dynarmic.lock.json) and verified by a
hash of their contents, because GitHub does not promise byte-identical archives. dynarmic gets
art/windows/arm/dynarmic.patch and is built as a static library with MinGW; art/windows/arm/
translator.cpp is linked over it. --linux builds the same patched library for this machine, for
the AArch64 instruction tests (scripts/arm64-instruction-tests.py).
"""
import argparse,hashlib,io,json,os,shutil,subprocess,sys,tarfile,urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'art/windows/arm'
LOCK=SOURCE/'dynarmic.lock.json'
# A normal export table: one function. Nothing beside Windows' own DLLs is imported.
IMPORTS={'KERNEL32.dll','msvcrt.dll','ADVAPI32.dll','ntdll.dll','USER32.dll'}

def require(value,message):
    if not value:raise RuntimeError(message)
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def tree_hash(members):
    """SHA-256 over the sorted 'mode path sha256' lines of the regular files (path below the archive's root)."""
    lines=['%s %s %s\n'%('x' if mode&0o100 else '-',name,hashlib.sha256(data).hexdigest()) for name,(mode,data) in sorted(members.items())]
    return hashlib.sha256(''.join(lines).encode()).hexdigest()
def read_archive(raw):
    members={};links={}
    with tarfile.open(fileobj=io.BytesIO(raw),mode='r:gz') as archive:
        for m in archive:
            parts=Path(m.name).parts
            require(not m.name.startswith('/') and '..' not in parts,'Unsafe archive member '+m.name)
            if len(parts)<2:continue
            name='/'.join(parts[1:])
            if m.isfile():members[name]=(m.mode,archive.extractfile(m).read())
            elif m.issym() or m.islnk():links[name]=m.linkname  # none is needed by the build
    return members
def fetch(row,cache):
    project=row['repository'].removeprefix('https://github.com/')
    file=cache/('%s-%s.tar.gz'%(project.replace('/','-'),row['commit'][:12]))
    url='https://codeload.github.com/%s/tar.gz/%s'%(project,row['commit'])
    if not file.exists():
        for attempt in range(4):
            try:
                with urllib.request.urlopen(url,timeout=120) as r:raw=r.read(row['max_bytes']+1)
                break
            except OSError:
                if attempt==3:raise
        require(len(raw)<=row['max_bytes'],row['repository']+': larger than expected')
        part=file.with_suffix('.part');part.write_bytes(raw);part.replace(file)
    return read_archive(file.read_bytes())
def place(row,cache,work):
    members=fetch(row,cache);actual=tree_hash(members)
    require(actual==row['tree_sha256'],'%s: contents %s are not the pinned %s'%(row['repository'],actual,row['tree_sha256']))
    root=work/row['destination'];only=row.get('only')
    for name,(mode,data) in members.items():
        if only and not name.startswith(tuple(only)):continue
        path=root/name;path.parent.mkdir(parents=True,exist_ok=True)
        require(not path.exists() or path.read_bytes()==data,'Two archives have '+str(path));path.write_bytes(data)
        if mode&0o100:path.chmod(0o755)
    return {'repository':row['repository'],'commit':row['commit'],'tree_sha256':actual}
def run(argv,log,**k):
    r=subprocess.run([str(a) for a in argv],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors='replace',**k)
    with open(log,'a') as f:f.write('$ '+' '.join(map(str,argv))+'\n'+r.stdout)
    require(r.returncode==0,'Command failed (%d): %s\n%s'%(r.returncode,argv[0],r.stdout[-5000:]));return r.stdout

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--output',required=True);p.add_argument('--cache',required=True);p.add_argument('--work',required=True)
    p.add_argument('--linux',action='store_true',help='the static library for this machine instead of the DLL (tests)')
    p.add_argument('--jobs',type=int,default=2);p.add_argument('--print-tree-hashes',action='store_true')
    a=p.parse_args();cache=Path(a.cache).resolve();cache.mkdir(parents=True,exist_ok=True)
    lock=json.loads(LOCK.read_text())
    if a.print_tree_hashes:
        for row in lock['sources']:print(row['repository'],tree_hash(fetch(row,cache)))
        return
    work=Path(a.work).resolve();require(not work.exists(),'Work directory exists: '+str(work));work.mkdir(parents=True)
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True);log=out/('build-linux.log' if a.linux else 'build.log');log.write_text('')
    report={'built':False,'lock_sha256':sha(LOCK)}
    try:
        with ThreadPoolExecutor(4) as pool:list(pool.map(lambda row:fetch(row,cache),lock['sources']))
        report['sources']=[place(row,cache,work) for row in lock['sources']]
        tree=work/'dynarmic';patch=SOURCE/lock['patch']['file']
        require(sha(patch)==lock['patch']['sha256'],'dynarmic.patch is not the pinned one: '+sha(patch))
        run(['patch','-p1','--no-backup-if-mismatch','-i',patch],log,cwd=tree)
        build=work/'build';boost=work/'boost/include'
        prefix='-ffile-prefix-map=%s=arm'%work
        options=['-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DDYNARMIC_USE_BUNDLED_EXTERNALS=ON','-DDYNARMIC_WARNINGS_AS_ERRORS=OFF','-DDYNARMIC_TESTS=OFF',
                 '-DBoost_INCLUDE_DIR=%s'%boost,'-DCMAKE_C_FLAGS='+prefix]
        if a.linux:options+=['-DCMAKE_CXX_FLAGS='+prefix]
        else:options+=['-DDYNARMIC_ENABLE_NO_EXECUTE_SUPPORT=ON','-DCMAKE_CXX_FLAGS=%s -DXBYAK_CPU_CACHE=0'%prefix,'-DCMAKE_SYSTEM_NAME=Windows','-DCMAKE_SYSTEM_PROCESSOR=x86_64',
                       '-DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix','-DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix']
        run(['cmake','-S',tree,'-B',build]+options,log)
        run(['cmake','--build',build,'-j',str(a.jobs),'--target','dynarmic'],log)
        found=lambda name:next(iter(sorted(build.rglob(name))),None)
        libraries=[found(n) for n in ('libdynarmic.a','libfmt.a','libZydis.a','libZycore.a')]+sorted(build.rglob('libmcl*.a'))
        require(all(libraries) and len(libraries)>=5,'Missing static library: %r'%libraries)
        if a.linux:
            for l in libraries:shutil.copyfile(l,out/l.name)
            if (out/'include').exists():shutil.rmtree(out/'include')
            shutil.copytree(tree/'src/dynarmic',out/'include/dynarmic',ignore=lambda d,names:[n for n in names if not (Path(d)/n).is_dir() and not n.endswith(('.h','.inc'))])
            report['libraries']=[l.name for l in libraries]
        else:
            dll=out/'AndroDosArm.dll';cxx='x86_64-w64-mingw32-g++-posix'
            report['compiler']=run([cxx,'--version'],log).splitlines()[0]
            run([cxx,'-std=c++20','-O2','-g0','-Wall','-Wextra','-Werror','-mcx16',prefix,'-ffile-prefix-map=%s=androdos'%ROOT,'-I',tree/'src',SOURCE/'translator.cpp']+libraries+
                ['-shared','-static','-s','-Wl,--no-insert-timestamp','-Wl,--dynamicbase,--nxcompat,--high-entropy-va','-o',dll],log)
            dump=run(['x86_64-w64-mingw32-objdump','-p',dll],log)
            imports=sorted({l.split('DLL Name:')[1].strip() for l in dump.splitlines() if 'DLL Name:' in l})
            require({i.lower() for i in imports}<={i.lower() for i in IMPORTS},'Unexpected imports: %r'%imports)
            require('AndroDosArmStart' in dump,'AndroDosArmStart is not exported')
            # Runs on the Windows hosts of the gate; not shipped.
            run([cxx,'-std=c++20','-O2','-g0','-Wall','-Wextra','-Werror',prefix,'-ffile-prefix-map=%s=androdos'%ROOT,ROOT/'tests/arm32/translator_test.cpp','-static','-s','-Wl,--no-insert-timestamp','-o',out/'translator_test.exe'],log)
            report['output']={'file':dll.name,'bytes':dll.stat().st_size,'sha256':sha(dll),'imports':imports}
        licenses=out/'licenses';licenses.mkdir(exist_ok=True)
        for row in lock['licenses']:
            text=(work/row['source']).read_bytes();require(hashlib.sha256(text).hexdigest()==row['sha256'],'License text changed: '+row['source'])
            (licenses/row['file']).write_bytes(text)
        report['built']=True
    except BaseException as e:report['error']=str(e)[-6000:];raise
    finally:(out/('report-linux.json' if a.linux else 'report.json')).write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({'built':report['built'],'output':report.get('output'),'libraries':report.get('libraries')}))
if __name__=='__main__':main()
