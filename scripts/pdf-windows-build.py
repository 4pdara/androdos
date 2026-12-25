"""Build libpdfclient.so (PDFium and the JNI of android.graphics.pdf) for Windows x64.

android.graphics.pdf.PdfRenderer (framework.jar has the Java classes of the
MediaProvider module) loads "pdfclient" the first time an app opens a PDF. The
engine's loader resolves it to libpdfclient.so beside the engine: a PE DLL
exporting only JNI_OnLoad, as libframework-connectivity-jni
(scripts/connectivity-windows-build.py). See art/framework/PDF-HOST.md.

Sources are the tree-locked snapshot of art/framework/pdf-inputs.lock.json
(framework-native-sources.py --profile pdf): external/pdfium and libpdfclient at
android-16.0.0_r1, compiled unchanged. The units are read from the original
Android.bp files (libpdfium_static and its parts, libpdfclient), so there is no
JavaScript and no XFA, as on a device. PdfEditor.cpp and PdfUtils.cpp are
hwui's, from the graphics snapshot. FreeType, libpng, libjpeg-turbo and Skia's
matrix are the archives the resource provider links; ICU is AndroDosIcu.dll; zlib is
the MinGW sysroot's, as for the other modules. Host code is
art/framework/windows/pdf. A build is not runtime proof.
"""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess,thread_locks
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_sources',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
sha=graphics.sha;read=graphics.read;require=graphics.require
HOST=ROOT/'art/framework/windows/pdf'
# Files by path: font_folder.cpp takes their place.
REPLACED=['core/fxcrt/fx_folder_posix.cpp','core/fxcrt/cfx_fileaccess_posix.cpp']

def modules(pdfium):
    """name -> (directory, srcs, exclude_srcs, static libraries) of every cc_library_static."""
    found={}
    for bp in sorted(pdfium.rglob('Android.bp')):
        text=re.sub(r'^\s*//.*$','',bp.read_text(),flags=re.M)
        for block in re.findall(r'^cc_library_static \{\n(.*?)^\}',text,re.S|re.M):
            def strings(key):
                match=re.search(r'^    '+key+r': \[(.*?)\]',block,re.S|re.M)
                return re.findall(r'"([^"]+)"',match.group(1)) if match else []
            found[re.search(r'name: "([^"]+)"',block).group(1)]=(bp.parent,strings('srcs'),strings('exclude_srcs'),strings('whole_static_libs'))
    return found

def units(pdfium):
    known=modules(pdfium);names=[]
    parts=known['libpdfium_static'][3]
    require(len(parts)==22 and not any('v8' in part or 'xfa' in part for part in parts),'Original libpdfium_static selection changed: '+repr(parts))
    for part in parts:
        directory,srcs,exclude,_=known[part];chosen=set()
        for pattern in srcs:chosen|=set(directory.glob(pattern))
        for pattern in [*exclude,'**/*_unittest.cpp','**/*_embeddertest.cpp']:chosen-=set(directory.glob(pattern))
        require(chosen or part=='libpdfium-skia_shared','No units for '+part)
        names+=sorted(file.relative_to(pdfium).as_posix() for file in chosen)
    require(len(set(names))==len(names) and all(name in names for name in REPLACED),'Original PDFium units changed')
    return names

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['sources','graphics-sources','fonts','codecs','skia','resources','core-build','core-link','java-native','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources,graphics_sources,fonts,codecs,skia,resources,build,core,native=(Path(v).resolve() for v in [a.sources,a.graphics_sources,a.fonts,a.codecs,a.skia,a.resources,a.core_build,a.core_link,a.java_native])
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir();runtime=out/'runtime';runtime.mkdir()
    report={'linked':False,'java_executed':False,'production_configuration':False,'sources':[],'builder_sha256':sha(Path(__file__))}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/pdf-inputs.lock.json');graphics.checked_snapshot(graphics_sources,ROOT/'art/framework/graphics-inputs.lock.json')
        b=read(build/'report.json');linked=read(core/'report.json');n=read(native/'report.json');f=read(fonts/'report.json');c=read(codecs/'report.json');k=read(skia/'report.json');r=read(resources/'report.json')
        require(b['passed'] and linked['linked'] and linked['build_report_sha256']==sha(build/'report.json') and n['linked'],'Complete original core provenance required')
        for row in n['outputs']:require(sha(native/'runtime'/row['file'])==row['sha256'],'Changed Java native bundle')
        for part,folder in [(f,fonts),(c,codecs),(k,skia)]:
            require(part['compiled'] and part['graphics_source_report_sha256']==sha(graphics_sources/'report.json') and part['core_build_report_sha256']==sha(build/'report.json'),'Unchecked graphics archive: '+folder.name)
        require(r['compiled'] and r['core_build_report_sha256']==sha(build/'report.json'),'Unchecked resource archive')
        freetype=next(row for row in f['static_archives'] if row['file']=='libandrodos-freetype-windows.a')
        archives=[]
        for folder,row in [(fonts,freetype),(codecs,c['static_archive']),(skia,k['static_archive']),(resources,r['static_archive'])]:
            require(sha(folder/row['file'])==row['sha256'],'Changed static archive '+row['file']);archives.append(folder/row['file'])
        report.update(source_report_sha256=sha(sources/'report.json'),graphics_source_report_sha256=sha(graphics_sources/'report.json'),core_build_report_sha256=sha(build/'report.json'),archives=[{'file':x.name,'sha256':sha(x)} for x in archives])
        root=sources/'source';pdfium=root/'external/pdfium';client=root/'packages/providers/MediaProvider/pdf/framework/libs/pdfClient';other=graphics_sources/'source'
        ft=other/'external/freetype';hwui=other/'frameworks/base/libs/hwui'
        text=(client/'Android.bp').read_text();require('"*.cc",\n        "utils/*.cc"' in text and '"*_test.cc"' in text,'Original libpdfclient selection changed')
        client_units=sorted(x.relative_to(client).as_posix() for x in [*client.glob('*.cc'),*client.glob('utils/*.cc')] if not x.name.endswith('_test.cc'))
        core_flags=b['compiler_flags'];toolchain=core_flags[:3]
        require(toolchain[1]=='--target=x86_64-w64-windows-gnu' and toolchain[2].startswith('--sysroot='),'Unexpected core toolchain')
        system=[flag for i,x in enumerate(core_flags) if x=='-isystem' for flag in (x,core_flags[i+1])]
        # PDFium: the core's code generation and the original Android.bp's flags.
        common=toolchain+system+['-DNDEBUG','-DNOMINMAX','-DNOGDI','-DNOUSER','-DWIN32_LEAN_AND_MEAN','-D_WIN32_WINNT=0x0a00','-ffunction-sections','-fdata-sections','-ftrivial-auto-var-init=zero','-mno-red-zone','-femulated-tls',
                '-O2','-fstrict-aliasing','-fexceptions','-Wno-implicit-fallthrough','-Wno-missing-field-initializers','-Wno-non-virtual-dtor','-Wno-unused-parameter','-Wno-missing-braces','-Wno-unused-function',
                '-Wno-ignored-attributes','-DOPJ_STATIC','-DPNG_PREFIX','-DPNG_USE_READ_MACROS','-DU_SHOW_CPLUSPLUS_API=0',
                '-include',str(HOST/'pdfium_host.h'),'-I',str(pdfium),'-I',str(pdfium/'third_party')]
        icu=build/'extra/source/external/icu'
        common+=['-I',str(ft/'include'),'-I',str(ft/'include/freetype'),'-I',str(codecs/'jpeg'),'-I',str(icu/'icu4c/source/common'),'-I',str(icu/'android_icu4c/include')]
        # The JNI: the core's view, as connectivity-windows-build.py. Positions are 32-bit (guest_files.h).
        # include_jni first: its JNIEXPORT exports nothing here.
        jni=toolchain+['-I',str(native/'source/libnativehelper/include_jni'),'-I',str(HOST/'include')]+[x for x in core_flags[3:] if not x.startswith('-std=') and x!='-D_FILE_OFFSET_BITS=64']
        jni+=['-std=gnu++20','-O2','-fexceptions','-UNOGDI','-UNOUSER','-DANDRODOS_ART_CRITICAL_JNI','-DWIN32_LEAN_AND_MEAN','-USTATIC_LIB','-fvisibility=hidden','-Wno-unused-parameter','-Wno-ignored-attributes']
        for directory in [native/'source/libnativehelper/include',native/'source/libnativehelper/include_platform_header_only',native/'source/libnativehelper/header_only_include',
                          pdfium/'public',pdfium,client,client/'utils',HOST,HOST.parent]:
            require(directory.is_dir(),'Missing include directory '+str(directory));jni+=['-I',str(directory)]
        guest=['-include',str(HOST/'guest_files.h')]
        editor=jni+guest+['-I',str(hwui/'jni'),'-I',str(hwui),'-I',str(other/'external/skia'),'-I',str(other/'external/skia/include/core'),'-I',str(other/'external/skia/win'),'-I',str(other/'external/skia/include/config'),
                          '-DFPDF_InitLibrary=AndroDosPdfKeepLibrary','-DFPDF_DestroyLibrary=AndroDosPdfKeepLibrary','-DLOG_TAG="PdfEditor"','-DSK_R32_SHIFT=0']
        entries=[]
        for name in units(pdfium):
            if name in REPLACED:continue
            flags=common+(['-x','c','-std=gnu11'] if name.endswith('.c') else ['-std=gnu++20'])
            if name=='core/fxcrt/fx_memory_malloc.cpp':flags=flags+['-DANDRODOS_PDF_BOUNDED_HEAP']
            if name=='core/fxge/cfx_face.cpp':flags=flags+['-DFT_Open_Face=AndroDosPdfOpenFace']
            entries.append(('pdfium/'+name,pdfium/name,flags))
        for name in client_units:
            flags=jni+['-include',str(HOST/'client_host.h')]+(guest if name in ['document.cc','file.cc','linux_fileops.cc'] else [])
            if name in ['pdf_document_jni.cc']:flags=flags+['-DJNI_OnLoad=AndroDosPdfClientOnLoad']
            entries.append(('pdfclient/'+name,client/name,flags))
        entries+=[('hwui/PdfUtils.cpp',hwui/'jni/pdf/PdfUtils.cpp',editor),('host/pdf_editor.cpp',HOST/'pdf_editor.cpp',editor),('host/pdf_jni.cpp',HOST/'pdf_jni.cpp',jni),
                  ('host/pdf_host.cpp',HOST/'pdf_host.cpp',jni),('host/font_folder.cpp',HOST/'font_folder.cpp',common+['-std=gnu++20']),('host/code_points.cpp',HOST/'code_points.cpp',common+['-std=gnu++20'])]
        report.update(pdfium_units=sum(name.startswith('pdfium/') for name,_,_ in entries),client_units=len(client_units))
        def compile(entry):
            name,path,flags=entry;target=objects/(name.replace('/','_')+'.o')
            proc=subprocess.run(flags+['-ferror-limit=5','-c',str(path),'-o',str(target)],capture_output=True,text=True,timeout=600)
            target.with_suffix('.log').write_text(proc.stdout+proc.stderr)
            row={'file':name,'source_sha256':sha(path),'exit':proc.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',proc.stderr)[:5]}
            if not proc.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row)
                if row['exit']:print(json.dumps({x:row[x] for x in ['file','errors']}),flush=True)
        save();require(all(row['exit']==0 for row in report['sources']),'Original PDFium compilation failed; inspect logs')
        admitted={row['file']:row['sha256'] for row in linked['input_objects']};support=[]
        for row in read(build/'dex/report.json')['commands']:
            cmd=row['command']
            if '-c' in cmd and '-o' in cmd:
                obj=Path(cmd[cmd.index('-o')+1])
                if obj.name.startswith(('base-','log-')) or obj.name=='fmt.o':
                    require(str(obj) in admitted and sha(obj)==admitted[str(obj)],'Unverified logging support object');support.append(obj)
        require(support,'Missing original liblog closure')
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD required')
        dll=runtime/'libpdfclient.so'
        cmd=toolchain+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared',*thread_locks.link_flags(toolchain,out),'-Wl,--gc-sections','-Wl,--error-limit=0','-Wl,--exclude-all-symbols','-Wl,--dynamicbase,--high-entropy-va,--nxcompat',
             *[str(objects/(name.replace('/','_')+'.o')) for name,_,_ in entries],'-Wl,--start-group',*map(str,archives),'-Wl,--end-group',*map(str,support),
             str(native/'runtime/AndroDosNativeHelper.dll.a'),str(native/'runtime/AndroDosIcu.dll.a'),str(Path(toolchain[2].split('=',1)[1])/'lib/libz.a'),'-latomic','-ladvapi32','-o',str(dll)]
        proc=subprocess.run(cmd,capture_output=True,text=True,timeout=300);(out/'link.log').write_text(proc.stdout+proc.stderr);report['link_command']=cmd
        require(proc.returncode==0,'libpdfclient link failed: '+proc.stderr[-3500:])
        subprocess.run(['x86_64-w64-mingw32-strip','--strip-debug',str(dll)],check=True)
        headers=subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(dll)],text=True);(out/'pe-headers.txt').write_text(headers)
        require('HIGHLOW' not in headers and all(flag in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']),'Unsafe libpdfclient image')
        imports=re.findall(r'DLL Name: ([^\r\n]+)',headers)
        require(all(x.lower() in ['kernel32.dll','msvcrt.dll','advapi32.dll','androdosnativehelper.dll','androdosicu.dll'] for x in imports),'Unexpected libpdfclient import: '+repr(imports))
        exports=re.search(r'\[Ordinal/Name Pointer\] Table\n(.*?)\n\n',headers,re.S)
        names=re.findall(r'\]\s+(\S+)',exports.group(1)) if exports else []
        require(names==['JNI_OnLoad'],'libpdfclient must export only JNI_OnLoad: '+repr(names))
        # The notices travel with the library: PDFium's LICENSE and the heads of the libraries in it.
        notice=(HOST/'NOTICE.txt').read_text()
        for title,file in [('Anti-Grain Geometry 2.3','agg23/agg_basics.h'),('Little CMS 2.15','lcms/src/cmserr.c'),('OpenJPEG 2.5.0','libopenjpeg/openjpeg.c'),('Abseil','abseil-cpp/absl/types/variant.h')]:
            text=(pdfium/'third_party'/file).read_text();head=re.match(r'(?:\s*//[^\n]*\n)+|\s*/\*.*?\*/',text,re.S)
            require(head and 'opyright' in head.group(0),'No notice in '+file);notice+='\n==== '+title+' ====\n\n'+head.group(0).strip()+'\n'
        notice+='\n==== PDFium ====\n\n'+(pdfium/'LICENSE').read_text()
        (runtime/'PDFIUM-NOTICE.txt').write_text(notice)
        report.update(linked=True,imports=imports,exports=names,output={'file':'runtime/'+dll.name,'bytes':dll.stat().st_size,'sha256':sha(dll)})
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report.get(k) for k in ['linked','pdfium_units','client_units','output']}))
if __name__=='__main__':main()
