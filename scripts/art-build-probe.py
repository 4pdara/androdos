"""Compile genuine ART translation units; never claim these probes build a runtime."""
from pathlib import Path
import argparse, hashlib, json, os, platform, re, shutil, subprocess, time, sys
p=argparse.ArgumentParser();p.add_argument('--snapshot',required=True);p.add_argument('--output',required=True);p.add_argument('--arch',choices=['x64','arm64'],default='x64');p.add_argument('--android',action='store_true');a=p.parse_args()
snapshot=Path(a.snapshot).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True);source=snapshot/'source'
for spec in json.loads((snapshot/'source-manifest.json').read_text()):
    b=(snapshot/spec['file']).read_bytes();assert len(b)==spec['bytes'] and hashlib.sha256(b).hexdigest()==spec['sha256']
units=['dalvikvm/dalvikvm.cc','runtime/runtime.cc','runtime/thread.cc','runtime/thread_linux.cc','runtime/runtime_linux.cc','runtime/monitor_linux.cc','runtime/jni/java_vm_ext.cc','libartbase/base/mem_map.cc','runtime/base/mutex.cc','sigchainlib/sigchain.cc','libnativebridge/native_bridge.cc','libartpalette/apex/palette.cc']
if a.android:
    units=[u.replace('thread_linux.cc','thread_android.cc').replace('runtime_linux.cc','runtime_android.cc').replace('monitor_linux.cc','monitor_android.cc') for u in units]
includes=['art','art/runtime','art/libartbase','art/libdexfile','art/libprofile','art/libartpalette/include','art/libnativebridge/include','art/libnativeloader/include','system/libbase/include','system/logging/liblog/include','system/core/libcutils/include','system/core/libutils/include','system/core/libsystem/include','system/libziparchive/include','external/fmtlib/include','libnativehelper/include','libnativehelper/include_jni','libnativehelper/header_only_include','libnativehelper/include_platform','libnativehelper/include_platform_header_only','external/tinyxml2','system/unwinding/libunwindstack/include','bionic/libc/platform','bionic/libc/async_safe/include','external/dlmalloc','external/dlmalloc/include','art/tools/cpp-define-generator','art/cmdline','art/libelffile','art/sigchainlib']
def path(p):return str(p).replace('\\','/')
project=out/'project';project.mkdir(exist_ok=True)
cmake=['cmake_minimum_required(VERSION 3.20)','project(AndroDosArtSourceProbes LANGUAGES CXX)','set(CMAKE_CXX_STANDARD 20)','set(CMAKE_CXX_STANDARD_REQUIRED ON)','set(CMAKE_CXX_EXTENSIONS OFF)','set(CMAKE_EXPORT_COMPILE_COMMANDS ON)']
generated=out/'generated';generated.mkdir(exist_ok=True)
definitions=['NDEBUG','ART_BASE_ADDRESS=0x70000000','ART_DEFAULT_GC_TYPE_IS_CMC','ART_USE_TLAB=1','ART_USE_GENERATIONAL_GC=1','ART_PAGE_SIZE_AGNOSTIC=1','ART_FRAME_SIZE_LIMIT=1744']
definitions += ['ART_STACK_OVERFLOW_GAP_'+arch+'=8192' for arch in ['arm','arm64','riscv64','x86','x86_64']]
if a.android:definitions += ['ART_TARGET','ART_TARGET_ANDROID']
flags=json.loads((snapshot/'generated-flags/report.json').read_text())
for spec in flags['files']:
    assert hashlib.sha256((snapshot/spec['file']).read_bytes()).hexdigest()==spec['sha256']
apex=json.loads((snapshot/'generated-apex/report.json').read_text())
assert apex['status']=='generated-not-runtime' and apex['inputs_verified']
for spec in apex['files']:
    data=(snapshot/spec['file']).read_bytes()
    assert len(data)==spec['bytes'] and hashlib.sha256(data).hexdigest()==spec['sha256']
includes += ['system/tools/xsdc/utils/include']
generated_includes=[generated,snapshot/'generated-flags/include',snapshot/'generated-apex/cpp/include']
include_paths=generated_includes+[source/d for d in includes]
if os.name!='nt':
    args=['-std=c++20','-S']+['-D'+d for d in definitions]+['-I'+path(d) for d in include_paths]
    cmake += ['set(ART_LAYOUT_FLAGS '+' '.join('"'+v+'"' for v in args)+')','if(CMAKE_CXX_COMPILER_TARGET)','list(APPEND ART_LAYOUT_FLAGS "--target=${CMAKE_CXX_COMPILER_TARGET}")','endif()','if(CMAKE_SYSROOT)','list(APPEND ART_LAYOUT_FLAGS "--sysroot=${CMAKE_SYSROOT}")','endif()',
              'add_custom_target(art_layout_assembly COMMAND "${CMAKE_CXX_COMPILER}" ${ART_LAYOUT_FLAGS} "'+path(source/'art/tools/cpp-define-generator/asm_defines.cc')+'" -o "'+path(generated/'asm_defines.s')+'" VERBATIM)']
patches=[];compiled_sources={}
policy=json.loads((Path(__file__).resolve().parents[1]/'art/probe-patches.json').read_text())
for u in units:
    compiled_sources[u]=source/'art'/u
    for patch in policy:
        if not a.android and patch['source']==u:
            original=compiled_sources[u].read_text();assert original.count(patch['old'])==1
            changed=original.replace(patch['old'],patch['new']);dest=project/'patched'/Path(u).name;dest.parent.mkdir(exist_ok=True);dest.write_text(changed)
            patches.append({**patch,'original_sha256':hashlib.sha256((source/'art'/u).read_bytes()).hexdigest(),'compiled_sha256':hashlib.sha256(dest.read_bytes()).hexdigest(),'compiled_file':str(dest.relative_to(out)).replace('\\','/')})
            compiled_sources[u]=dest
for i,u in enumerate(units):
    assert (source/'art'/u).is_file(),u
    cmake += [f'add_library(art_probe_{i} OBJECT "{path(compiled_sources[u])}")','target_include_directories(art_probe_'+str(i)+' PRIVATE '+' '.join('"'+path(d)+'"' for d in include_paths)+')',f'target_compile_definitions(art_probe_{i} PRIVATE '+ ' '.join(definitions)+')']
apex_sources=[snapshot/'generated-apex/cpp'/name for name in ['com_android_apex.cpp','com_android_apex_enums.cpp']]
cmake += ['add_library(art_apex_generated OBJECT '+' '.join('"'+path(f)+'"' for f in apex_sources)+')',
          'target_include_directories(art_apex_generated PRIVATE '+' '.join('"'+path(d)+'"' for d in include_paths)+')']
if not a.android:
    cmake += ['add_executable(art_apex_roundtrip "'+path(Path(__file__).resolve().parents[1]/'art/apex-roundtrip.cc')+'" "'+path(source/'external/tinyxml2/tinyxml2.cpp')+'" $<TARGET_OBJECTS:art_apex_generated>)',
              'target_include_directories(art_apex_roundtrip PRIVATE '+' '.join('"'+path(d)+'"' for d in include_paths)+')']
(project/'CMakeLists.txt').write_text('\n'.join(cmake)+'\n')
commands=[]
def run(command,label,timeout=120):
    start=time.monotonic()
    try:
        r=subprocess.run(command,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=timeout)
        status=r.returncode;text=r.stdout+r.stderr
    except subprocess.TimeoutExpired as e:status=124;text=(e.stdout or b'').decode(errors='replace') if isinstance(e.stdout,bytes) else (e.stdout or '')
    (out/(label+'.log')).write_text(text)
    value={'command':command,'exit':status,'seconds':time.monotonic()-start,'log':label+'.log'};commands.append(value);return value,text
build=out/'build';config=['cmake','-S',str(project),'-B',str(build)]
setup=[]
if a.android:
    ndks=sorted((Path(os.environ.get('ANDROID_HOME','/usr/local/lib/android/sdk'))/'ndk').glob('*/build/cmake/android.toolchain.cmake'))
    if not ndks:raise SystemExit('Real Android NDK toolchain is required; no header substitutes are used')
    config += ['-G','Ninja','-DCMAKE_TOOLCHAIN_FILE='+str(ndks[-1]),'-DANDROID_ABI='+('x86_64' if a.arch=='x64' else 'arm64-v8a'),'-DANDROID_PLATFORM=android-35']
elif os.name=='nt':config += ['-A','ARM64' if a.arch=='arm64' else 'x64','-T','ClangCL']
else:config += ['-G','Ninja','-DCMAKE_CXX_COMPILER='+str(shutil.which('clang++-18') or shutil.which('clang++'))]
r,text=run(config,'configure');setup.append(r)
if r['exit']!=0 and os.name=='nt' and not a.android:
    # Record toolchain setup failure separately from source compilation.
    build=out/'build-msvc';config=['cmake','-S',str(project),'-B',str(build),'-A','ARM64' if a.arch=='arm64' else 'x64'];r,text=run(config,'configure-msvc');setup.append(r)
results=[];generator_steps=[];generated_headers=[];extra_includes=[];include_adjustments=[];apex_compilation=None;apex_roundtrip={'status':'not-run'}
if r['exit']==0:
    apex_step,apex_log=run(['cmake','--build',str(build),'--config','Release','--target','art_apex_generated','--verbose'],'apex-generated-compile',120)
    apex_compilation={**apex_step,'compiler_errors':[line[:1400] for line in apex_log.splitlines() if re.search(r'error:|error C[0-9]+:',line)][:30]}
    if not a.android:
        link_step,link_log=run(['cmake','--build',str(build),'--config','Release','--target','art_apex_roundtrip','--verbose'],'apex-roundtrip-link',120)
        apex_roundtrip={'status':'blocked','link':link_step,'diagnostics':link_log[-12000:],'compiler_errors':[line[:1400] for line in link_log.splitlines() if re.search(r'error\s*:|error (?:C|LNK)[0-9]+:',line)][:30]}
        if link_step['exit']==0:
            executable=build/('Release/art_apex_roundtrip.exe' if os.name=='nt' else 'art_apex_roundtrip')
            execution,execution_log=run([str(executable)],'apex-roundtrip-run',30)
            apex_roundtrip.update({'status':'passed' if execution['exit']==0 else 'blocked','execution':execution,'output':execution_log})
    else:apex_roundtrip={'status':'not-run-cross-compiled','reason':'Android ELF is not executable on the build host'}
    if os.name!='nt':
        g,assembly_log=run(['cmake','--build',str(build),'--target','art_layout_assembly','--verbose'],'layout-assembly',120);generator_steps.append(g)
        if g['exit']==0:
            g,header=run([sys.executable,str(source/'art/tools/cpp-define-generator/make_header.py'),str(generated/'asm_defines.s')],'layout-header');generator_steps.append(g)
            if g['exit']==0:
                assert header.strip() and all(line.startswith('#define ') for line in header.splitlines())
                output=generated/'asm_defines.h';output.write_text(header)
                generated_headers.append({'file':str(output.relative_to(out)),'sha256':hashlib.sha256(output.read_bytes()).hexdigest(),'constants':len(header.splitlines()),'generator':'Original pinned ART asm_defines.cc -> target assembly -> original make_header.py'})
    for i,u in enumerate(units):
        attempts=[]
        for retry in range(5):
            r,text=run(['cmake','--build',str(build),'--config','Release','--target','art_probe_'+str(i),'--verbose'],f'unit-{i}-attempt-{retry}',90)
            attempts.append(r)
            if r['exit']==0:break
            matches=re.findall(r"fatal\s+error\s*:\s*['\"]([^'\"]+)['\"] file not found",text)
            additions=[]
            for header in sorted(set(matches)):
                candidates=[spec['file'] for spec in json.loads((snapshot/'source-manifest.json').read_text()) if spec['file'].startswith('source/art/') and spec['file'].endswith('/'+header)]
                if len(candidates)==1:
                    include=snapshot/candidates[0][:-len(header)].rstrip('/')
                    assert include.resolve().is_relative_to((snapshot/'source/art').resolve())
                    if str(include) not in extra_includes:
                        extra_includes.append(str(include));additions.append(include)
                        include_adjustments.append({'header':header,'include_directory':str(include),'source_file':candidates[0],'reason':'Unique genuine ART header; diagnostic include-path completion, no generated-header substitute'})
            if not additions or retry==4:break
            with (project/'CMakeLists.txt').open('a') as cmakefile:
                for include in additions:
                    for target in range(len(units)):
                        cmakefile.write('target_include_directories(art_probe_'+str(target)+' PRIVATE "'+path(include)+'")\n')
        normalized=re.sub(r'fatal\s+error\s*:\s*', 'fatal error: ', text)
        missing=re.findall(r"(?:fatal error: ['\"]([^'\"]+)['\"] file not found|Cannot open include file: '([^']+)')",normalized)
        missing=[x or y for x,y in missing]
        results.append({'source':'art/'+u,'source_sha256':hashlib.sha256((source/'art'/u).read_bytes()).hexdigest(),'attempts':attempts,**r,'missing_headers':sorted(set(missing)),'compiler_errors':[line[:1000] for line in normalized.splitlines() if re.search(r'error:|error C[0-9]+:',line)][:30],'diagnostics':text[:10000]+'\n[... full diagnostics in packaged log ...]\n'+text[-6000:]})
objects=[]
for pattern in ['*.o','*.obj']:
    for f in build.rglob(pattern):
        if 'art_probe_' in str(f) or 'art_apex_generated' in str(f):objects.append({'file':str(f.relative_to(out)).replace('\\','/'),'bytes':f.stat().st_size,'sha256':hashlib.sha256(f.read_bytes()).hexdigest()})
report={'kind':'ART source compilation diagnostics, not a full runtime build','art_commit':json.loads((snapshot/'source-inputs.lock.json').read_text())['art_commit'],'platform':platform.platform(),'target':('android-elf' if a.android else 'native-host')+'-'+a.arch,'setup':setup,'translation_units':results,'objects':objects,'compiled_units':sum(x['exit']==0 for x in results),'attempted_units':len(results),'source_verification':True,'source_modified':bool(patches),'applied_patches':patches,'include_adjustments':include_adjustments,'aconfig_generation':flags,'generated_headers':generated_headers,'generator_steps':generator_steps,'probe_configuration':{'defines':definitions,'art_base_address':'0x70000000','source':'platform/build/soong android/config.go, Android 16 r1; LibartImgHostBaseAddress/LibartImgDeviceBaseAddress','full_soong_flags_reproduced':False},'androdos_bionic_port_headers_used':False,'complete_soong_checkout':False,'full_art_build_attempted':False,'libart_linked':False,'java_executed':False,'apk_executed':False,'status':'blocked' if not results or any(x['exit']!=0 for x in results) else 'objects-only-not-runtime'}
report['apex_generation']=apex
report['apex_generated_compilation']=apex_compilation
report['apex_parser_roundtrip']=apex_roundtrip
if not apex_compilation or apex_compilation['exit']!=0:
    report['status']='blocked'
if not a.android and apex_roundtrip['status']!='passed':
    report['status']='blocked'
(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
summary=f"ART runtime: **NOT BUILT**. Compiled {report['compiled_units']}/{report['attempted_units']} genuine source translation units for {report['target']}. Java/APK: not executed. Status: {report['status']}.\n"
print(summary)
if os.environ.get('GITHUB_STEP_SUMMARY'):
    with open(os.environ['GITHUB_STEP_SUMMARY'],'a') as f:f.write(summary)
# A red diagnostic gate means source compilation is blocked, not a regression in the native probe engine.
raise SystemExit(1 if report['status']=='blocked' else 0)
