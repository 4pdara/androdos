"""Compare the source-built libz.so with Google's /system/lib64/libz.so, byte for byte in behaviour (CI only).

Google's libz.so, linker64, libc.so, libm.so and libdl.so come from the
Android 16 emulator system image pinned in
art/framework/bionic-google-reference.lock.json, extracted and SHA-256
checked by scripts/bionic-libm-compare.py's reference(); they are cached only,
never copied into the build output or any uploaded artifact (--work must be
outside them).

tests/bionic/libz-compare.c is built with the pinned NDK against the source's
own zlib.h and run on the Linux host with Android's linker64 and libc.so from
the image, once with Google's libz.so and once with ours.  It prints every
result, one per line: zlibVersion, zlibCompileFlags, zError, the CRC table,
compressBound; crc32/adler32 (and the _z forms) over deterministic inputs
(zeros, text, random, a ~1 MB mix, small and empty buffers) at every length up
to 300 and every alignment up to 16, crc32_combine/_combine64/_combine_gen/
_combine_op and adler32_combine; deflate at levels -1..9 with every strategy,
zlib/raw/gzip wrappers, small windows and every memLevel at level 6, each
output's SHA-256 and deflateBound, and inflate of every output (whole and in
small chunks); streaming deflate with every flush mode and deflateParams;
dictionaries, deflateCopy/Reset/Prime/Tune/Pending; gzip headers;
inflateValidate, inflateSync, inflateCopy, inflateBack and damaged streams
(return codes and messages); compress/compress2/uncompress/uncompress2; and
the gz* functions over files in a temporary directory (the file's SHA-256,
reads, seeks, gets, ungetc, append, transparent mode, damaged file, missing
file).  The outputs must be identical; a difference fails unless it is listed
in art/framework/bionic-libz-compare-allowed.json with its exact values and
an explanation.  The exports and version nodes of both files must match.
"""
import argparse,importlib.util,json,shutil,subprocess
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
ALLOWED=ROOT/'art/framework/bionic-libz-compare-allowed.json'
PROGRAM=ROOT/'tests/bionic/libz-compare.c'
spec=importlib.util.spec_from_file_location('bionic_libm_compare',ROOT/'scripts/bionic-libm-compare.py')
compare=importlib.util.module_from_spec(spec);spec.loader.exec_module(compare)
build=compare.build;require=build.require;sha=build.sha
RUNTIME=('linker64','libc.so','libm.so','libdl.so','libdl_android.so','ld-android.so')
TEST_API=36  # the image's API level: zlib.h hides the newer entry points below API 28

def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--libz-build',required=True,help='Output directory of bionic-libz-build.py (libz.so, include/, report.json)')
    p.add_argument('--cache',required=True,help='Cache for the extracted, SHA-256 verified reference files (never uploaded)')
    p.add_argument('--work',required=True,help='Scratch directory, outside any uploaded directory: it holds copies of Google\'s binaries')
    p.add_argument('--ndk');a=p.parse_args()
    built=Path(a.libz_build).resolve();cache=Path(a.cache).resolve();work=Path(a.work).resolve()
    require(not work.exists(),'Work directory exists: '+str(work));require(built not in work.parents and work!=built,'The work directory must be outside the build output')
    work.mkdir(parents=True)
    lock=json.loads(compare.LOCK.read_text());allowed_doc=json.loads(ALLOWED.read_text()) if ALLOWED.exists() else {'differences':[]};allowed=allowed_doc['differences']
    out=built/'google-comparison.json';result={'passed':False,'reference':{k:lock[k] for k in ('package','url','sha1','sha256','files')},'lock_sha256':sha(compare.LOCK)}
    def save():
        out.write_text(json.dumps(result,indent=2)+'\n')
        rp=built/'report.json'
        if rp.exists():
            r=json.loads(rp.read_text());r['google_comparison']={k:result.get(k) for k in ('passed','reference_source','ours_sha256','google_libz_sha256','symbols','lines','sections','differences_count','unexplained_differences','output_sha256','error')}
            r['google_comparison']['details']='google-comparison.json';rp.write_text(json.dumps(r,indent=2)+'\n')
    try:
        result['reference_source']=compare.reference(cache,work/'fetch',lock)
        ours=built/'libz.so';require(ours.is_file(),'Source-built libz.so missing');report=json.loads((built/'report.json').read_text())
        require(report.get('built') is True and sha(ours)==report['output']['sha256'],'Unbuilt or changed libz.so')
        result['ours_sha256']=sha(ours);result['google_libz_sha256']=sha(cache/'libz.so')
        ndk=build.ndk_root(a.ndk,json.loads((ROOT/report['lock']).read_text())['toolchain']['ndk_revision']);tc=ndk/'toolchains/llvm/prebuilt/linux-x86_64'
        # Exports, version nodes, imports and DT_NEEDED of both files.
        gexp,gimp=compare.dynamic_symbols(tc/'bin/llvm-readelf',cache/'libz.so');oexp,oimp=compare.dynamic_symbols(tc/'bin/llvm-readelf',ours)
        needed=lambda f:[l.split('[')[1].rstrip(']') for l in build.run([tc/'bin/llvm-readelf','--dynamic','-W',f]).splitlines() if '(NEEDED)' in l]
        result['symbols']={'google_exported':len(gexp),'ours_exported':len(oexp),'only_google':sorted(set(gexp)-set(oexp)),'only_ours':sorted(set(oexp)-set(gexp)),
                           'version_mismatch':sorted(n for n in set(gexp)&set(oexp) if gexp[n]!=oexp[n]),'google_versions':sorted(set(gexp.values())),'ours_versions':sorted(set(oexp.values())),
                           'google_imports':sorted(gimp),'ours_imports':sorted(oimp),'google_needed':needed(cache/'libz.so'),'ours_needed':needed(ours)}
        s=result['symbols']
        require(not s['only_google'] and not s['only_ours'] and not s['version_mismatch'] and s['google_versions']==s['ours_versions'],'Exports or version nodes differ from Google\'s libz.so')
        require(s['google_imports']==s['ours_imports'] and s['google_needed']==s['ours_needed'],'Imports or DT_NEEDED differ from Google\'s libz.so')
        # The test program, against the pinned source's zlib.h and linked to libz.so by name.
        exe=work/'libz-compare'
        build.run([tc/'bin/clang','--target=x86_64-linux-android%d'%TEST_API,'-O1','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-DZLIB_CONST','-I',built/'include',
                   '-fPIE','-pie',PROGRAM,'-o',exe,'-L',built,'-lz','-ldl'],log=work/'compile.log')
        result['program']={'source':str(PROGRAM.relative_to(ROOT)),'sha256':sha(PROGRAM),'target':'x86_64-linux-android%d'%TEST_API}
        outputs={}
        for label,libz in (('google',cache/'libz.so'),('ours',ours)):
            d=work/('run-'+label);d.mkdir()
            for n in RUNTIME:shutil.copyfile(cache/n,d/n)
            shutil.copyfile(libz,d/'libz.so');(d/'linker64').chmod(0o755)
            # The same, empty directory for each run: gzerror messages carry the file's path.
            gz=work/'gz';shutil.rmtree(gz,ignore_errors=True);gz.mkdir()
            r=subprocess.run([str(d/'linker64'),str(exe),str(gz)],env={'LD_LIBRARY_PATH':str(d),'PATH':'/usr/bin:/bin'},stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=1800)
            (work/('libz-%s.stderr'%label)).write_bytes(r.stderr);require(r.returncode==0,'%s run failed (%d): %s'%(label,r.returncode,r.stderr.decode(errors='replace')[-2000:]))
            lines=r.stdout.decode('utf-8',errors='replace').splitlines()
            require(lines and lines[0]=='LIBZ '+str(d/'libz.so'),'%s run did not load the intended libz.so: %s'%(label,lines[:1]))
            require(lines[-1]=='END','%s run did not finish'%label)
            (work/('libz-%s.txt'%label)).write_text('\n'.join(lines[1:])+'\n');outputs[label]=lines[1:]
        g,o=outputs['google'],outputs['ours'];require(len(g)==len(o),'Different number of result lines: %d %d'%(len(g),len(o)))
        sections={};differences=[]
        for lg,lo in zip(g,o):
            key=' '.join(lg.split(' ')[:2]);section=lg.split(' ')[0].split('=')[0];sections[section]=sections.get(section,0)+1
            if lg!=lo:
                entry={'key':key,'google':lg,'ours':lo}
                entry['explained']=any(x['google']==lg and x['ours']==lo for x in allowed);differences.append(entry)
        unexplained=[d for d in differences if not d['explained']]
        result.update(lines=len(g),sections=dict(sorted(sections.items())),differences=differences,differences_count=len(differences),unexplained_differences=len(unexplained),
                      allowed_explanation=allowed_doc.get('explanation'),output_sha256={'google':sha(work/'libz-google.txt'),'ours':sha(work/'libz-ours.txt')},
                      all_identical=not differences,
                      method='NDK %s test executable (tests/bionic/libz-compare.c) run as linker64 <exe> <dir> with LD_LIBRARY_PATH holding Google\'s linker64, libc.so, libm.so, libdl.so, libdl_android.so, ld-android.so and either libz.so; the first output line (dladdr of deflate) proves which libz.so was loaded'%build.run([tc/'bin/clang','--version']).splitlines()[0])
        require(not unexplained,'%d unexplained differences between our libz.so and Google\'s: %s'%(len(unexplained),json.dumps(unexplained[:5])))
        result['passed']=True
    except BaseException as e:result['error']=str(e)[-4000:];raise
    finally:save()
    print(json.dumps({k:result.get(k) for k in ('passed','lines','differences_count','unexplained_differences')}))
if __name__=='__main__':main()
