#!/usr/bin/env python3
"""Link the verified Windows interpreter objects; no VM/Java execution claim."""
import argparse
import concurrent.futures
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

REPO=Path(__file__).resolve().parents[1]
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',required=True);parser.add_argument('--output',required=True)
    parser.add_argument('--jobs',type=int,default=3)
    args=parser.parse_args();build=Path(args.build).resolve();out=Path(args.output).resolve()
    report=json.loads((build/'report.json').read_text())
    if not report['passed'] or report['build_profile']!='windows-interpreter' or report['collector']!='SS':
        raise ValueError('A complete, successful Windows SS build is required')
    profile=json.loads((REPO/'art/windows/vm/source-profile.json').read_text())
    if digest(REPO/'art/windows/vm/source-profile.json')!=report['windows_profile_sha256']:
        raise ValueError('Windows source profile changed after compilation')
    if {row['file'] for row in report['sources'] if row['file'] in profile['runtime_sources']}!=set(profile['runtime_sources']):
        raise ValueError('Cannot link a partial runtime selection')
    out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    source=build/'dex/source';extra=build/'extra/source';flags=report['compiler_flags']
    result={'linked':False,'sources':[],'commands':[],'art_vm_created':False,'java_executed':False,
            'build_report_sha256':digest(build/'report.json'),'production_configuration':False}
    def save():(out/'report.json').write_text(json.dumps(result,indent=2)+'\n')
    def run(command,log):
        completed=subprocess.run(list(map(str,command)),capture_output=True,text=True,timeout=240)
        log.write(completed.stdout+completed.stderr)
        result['commands'].append({'command':list(map(str,command)),'exit':completed.returncode})
        if completed.returncode:raise RuntimeError('Command failed: '+completed.stderr[-5000:])
        return completed.stdout
    save()
    try:
        runtime_objects=[]
        for row in report['sources']:
            path=build/'objects'/(row['file'].replace('/','_')+'.o')
            if row['exit']!=0 or digest(path)!=row['object_sha256']:raise ValueError('Changed runtime object: '+row['file'])
            runtime_objects.append(path)
        foundation=json.loads((build/'dex/report.json').read_text());foundation_objects=[]
        for row in foundation['commands']:
            command=row['command']
            if '-c' not in command or '-o' not in command:continue
            path=Path(command[command.index('-o')+1])
            if path.suffix=='.o' and path.name not in ['provider.o','probe.o','artbase-base_membarrier.cc.o']:
                foundation_objects.append(path)
        # The source snapshot and objects are private products of the input build.
        # Preserve exact patch provenance for the original native bridge.
        patch=REPO/'art/windows/vm/runtime-dependencies.patch'
        members=re.findall(r'^diff --git a/(\S+) b/\1$',patch.read_text(),re.MULTILINE)
        if set(members)!={'art/libnativebridge/native_bridge.cc','art/libnativebridge/include/nativebridge/native_bridge.h'}:
            raise ValueError('Unexpected dependency patch members')
        dependency_source=out/'source';dependency_source.mkdir()
        for member in members:
            path=dependency_source/member;path.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source/member,path)
        with (out/'dependency-patch.log').open('w') as log:
            for options in [['--dry-run'],[]]:
                command=['patch','--batch','--fuzz=0','-p1',*options,'-i',str(patch)]
                completed=subprocess.run(command,cwd=dependency_source,capture_output=True,text=True,check=True)
                log.write(completed.stdout+completed.stderr)
        result['dependency_patch_sha256']=digest(patch)
        cpp_flags=flags+['-fno-exceptions','-fno-rtti','-I',str(extra/'external/lzma/C'),
                         '-I',str(source/'art/libnativeloader'),'-I',str(dependency_source/'art/libnativebridge/include')]
        cpp_names=['libnativebridge/native_bridge.cc','libnativeloader/native_loader.cpp',
                   'libprofile/profile/profile_compilation_info.cc','libprofile/profile/profile_boot_info.cc',
                   'libelffile/elf/xz_utils.cc','libelffile/stream/buffered_output_stream.cc',
                   'libelffile/stream/file_output_stream.cc','libelffile/stream/output_stream.cc',
                   'libelffile/stream/vector_output_stream.cc','odrefresh/odr_statslog_host.cc']
        entries=[]
        for name in cpp_names:
            path=(dependency_source/'art'/name) if name.startswith('libnativebridge/') else source/'art'/name
            entries.append(('original/'+name,path,cpp_flags+['-DZ7_ST']))
        # Includes in the native loader must see the dependency-patched bridge header first.
        for index,(name,path,options) in enumerate(entries):
            options=options[:3]+['-I',str(dependency_source/'art/libnativebridge/include')]+options[3:]
            entries[index]=(name,path,options)
        c_flags=[flag for flag in flags if not flag.startswith('-std=') and flag!='-fsized-deallocation']+['-x','c','-std=c11','-DZ7_ST',
                  '-I',str(extra/'external/cpu_features/include'),'-I',str(extra/'external/lzma/C')]
        c_names=['external/cpu_features/src/string_view.c','external/cpu_features/src/impl_x86_windows.c']
        lzma='7zAlloc 7zArcIn 7zBuf2 7zBuf 7zCrc 7zCrcOpt 7zDec 7zFile 7zStream Aes AesOpt Alloc Bcj2 Bra86 Bra BraIA64 CpuArch Delta LzFind Lzma2Dec Lzma2Enc Lzma86Dec Lzma86Enc LzmaDec LzmaEnc LzmaLib Ppmd7 Ppmd7Dec Ppmd7Enc Sha256 Sha256Opt Sort Xz XzCrc64 XzCrc64Opt XzDec XzEnc XzIn'.split()
        c_names += ['external/lzma/C/'+name+'.c' for name in lzma]
        c_names += ['external/lz4/lib/'+name for name in ['lz4.c','lz4hc.c','lz4frame.c','xxhash.c']]
        entries += [('original/'+name,extra/name,c_flags) for name in c_names]
        generated=out/'generated';generated.mkdir()
        with (out/'generators.log').open('w') as log:
            reference=json.loads((REPO/'art/vm/source-profile.json').read_text())
            text=run([sys.executable,source/'art/tools/generate_operator_out.py',source/'art/runtime',
                      *[source/'art/runtime'/name for name in reference['operator_headers']]],log)
            operators=generated/'runtime-operators.cc';operators.write_text(text)
            entries.append(('generated/runtime-operators.cc',operators,cpp_flags))
            compiler=source/'art/compiler/optimizing/intrinsics.cc';text=compiler.read_text()
            start=text.index('std::ostream& operator<<(std::ostream& os, const Intrinsics& intrinsic) {')
            end=text.index('\nstatic ObjPtr<',start);body=text[start:end]
            formatter=generated/'original-intrinsics-stream.cc'
            formatter.write_text(text[:text.index('#include')]+ '#include "intrinsics_enum.h"\n#include "intrinsics_list.h"\n#include <ostream>\nnamespace art {\n'+body+'\n}\n')
            result['original_intrinsics_formatter']={'original_sha256':digest(compiler),
                  'extracted_function_sha256':hashlib.sha256(body.encode()).hexdigest(),'generated_sha256':digest(formatter)}
            entries.append(('generated/original-intrinsics-stream.cc',formatter,cpp_flags))
        # Reuse the previously qualified original Palette client and Windows provider,
        # compiled with the same GNU CRT as this VM, in its own runtime directory.
        palette=REPO/'art/windows/palette';compat=out/'palette-compat';compat.mkdir()
        palette_lock=json.loads((palette/'upstream.lock.json').read_text())
        for row in palette_lock['files']:
            if digest(palette/row['local_path'])!=row['sha256']:raise ValueError('Changed original Palette input')
        shutil.copyfile(palette/'compat/dlfcn.h',compat/'dlfcn.h')
        palette_flags=[];skip=False
        for index,flag in enumerate(flags):
            if skip:skip=False;continue
            if flag=='-I' and index+1<len(flags) and flags[index+1]==str(REPO/'art/windows/vm/compat'):
                skip=True;continue
            palette_flags.append(flag)
        palette_flags += ['-I',str(compat),'-D__android_log_assert=androdos_palette_log_assert']
        entries += [('palette/client.cc',palette/'upstream/palette.cc',palette_flags),
                    ('palette/loader.cpp',palette/'loader.cpp',palette_flags+['-fno-emulated-tls']),
                    ('palette/backend.cpp',palette/'backend.cpp',flags+['-fno-emulated-tls'])]
        def compile_one(entry):
            name,path,options=entry;target=objects/(name.replace('/','_')+'.o');command=options+['-c',str(path),'-o',str(target)]
            completed=subprocess.run(command,capture_output=True,text=True,timeout=240)
            target.with_suffix('.log').write_text(completed.stdout+completed.stderr)
            row={'file':name,'source_sha256':digest(path),'command':command,'exit':completed.returncode,
                 'log':str(target.with_suffix('.log').relative_to(out))}
            if completed.returncode==0:row['object_sha256']=digest(target)
            else:row['errors']=re.findall(r'(?:fatal )?error: (.*)',completed.stderr)[:8]
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for row in pool.map(compile_one,entries):result['sources'].append(row);save()
        if any(row['exit'] for row in result['sources']):raise RuntimeError('Original dependency compilation failed')
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld')
        if not lld:raise RuntimeError('Native PE TLS requires LLD')
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        link=flags[:3]+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared','-Wl,--export-all-symbols']
        backend=objects/'palette_backend.cpp.o'
        with (out/'link.log').open('w') as log:
            run(link+[str(backend),str(palette/'backend.def'),'-o',str(out/'AndroDos.ArtPalette.System.dll')],log)
            dependencies=[objects/(row['file'].replace('/','_')+'.o') for row in result['sources'] if row['file']!='palette/backend.cpp']
            result['input_objects']=[{'file':str(path),'sha256':digest(path)} for path in foundation_objects+runtime_objects+dependencies]
            vm=out/'AndroDosArtVm.dll'
            run(link+['-Wl,--exclude-symbols,androdos_art_current_thread','-Wl,--out-implib,'+str(out/'AndroDosArtVm.dll.a'),
                *map(str,foundation_objects+runtime_objects+dependencies),
                str(Path(flags[2].split('=',1)[1])/'lib/libz.a'),'-lsynchronization','-ladvapi32','-lws2_32','-lbcrypt','-o',str(vm)],log)
            for path in [vm,out/'AndroDos.ArtPalette.System.dll']:
                headers=run(['x86_64-w64-mingw32-objdump','-p',str(path)],log)
                if 'HIGHLOW' in headers or any(flag not in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']):
                    raise ValueError('Unsafe native TLS relocation or missing ASLR/NX: '+path.name)
            for name in ['JNI_CreateJavaVM','JNI_GetCreatedJavaVMs','JNI_GetDefaultJavaVMInitArgs']:
                if name not in subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(vm)],text=True):
                    raise ValueError('Missing public ART entry point: '+name)
            probe=objects/'load-probe.o'
            run(flags+['-c',str(REPO/'art/windows/vm/load_probe.cpp'),'-o',str(probe)],log)
            run(flags[:3]+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-municode',str(probe),
                          '-o',str(out/'art-vm-load-probe.exe')],log)
        result['linked']=True
        result['outputs']=[{'file':path.name,'bytes':path.stat().st_size,'sha256':digest(path)} for path in [vm,out/'AndroDos.ArtPalette.System.dll',out/'art-vm-load-probe.exe']]
    except BaseException as error:
        result['error']=str(error);raise
    finally:save()
    print(json.dumps({key:result[key] for key in ['linked','art_vm_created','java_executed']}))

if __name__=='__main__':main()
