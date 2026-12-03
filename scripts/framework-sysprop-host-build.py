"""Build and run original AOSP C++ sysprop generation on Linux, not an Android VM."""
import argparse,hashlib,importlib.util,json,re,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_inputs',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
sha=graphics.sha;read=graphics.read;require=graphics.require
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','dependencies','snapshot','protoc','protobuf-include','protobuf-library','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--compiler',default='clang++-18');a=p.parse_args()
    sources=Path(a.sources).resolve();deps=Path(a.dependencies).resolve();snapshot=Path(a.snapshot).resolve();protoc=Path(a.protoc).resolve();pb_include=Path(a.protobuf_include).resolve();pb_library=Path(a.protobuf_library).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);generated=out/'generated';generated.mkdir();native=out/'hwui';native.mkdir();public=out/'public';public.mkdir()
    report={'built':False,'generator_executed':False,'java_executed':False,'art_vm_created':False,'ui_verified':False,'builder_sha256':sha(Path(__file__)),'commands':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    def run(command,label):
        result=subprocess.run(list(map(str,command)),capture_output=True,text=True,timeout=300);(out/(label+'.log')).write_text(result.stdout+result.stderr);report['commands'].append({'command':list(map(str,command)),'exit':result.returncode});save();require(result.returncode==0,'Original sysprop '+label+' failed; inspect logs');return result.stdout
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');graphics.checked_snapshot(deps,ROOT/'art/framework/hwui-inputs.lock.json')
        spec=importlib.util.spec_from_file_location('original_vm_build',ROOT/'scripts/art-vm-build.py');host=importlib.util.module_from_spec(spec);spec.loader.exec_module(host);host.snapshot(snapshot,read(ROOT/'art/vm/manifest-lock.json')['base'])
        compiler=shutil.which(a.compiler);require(compiler and protoc.is_file() and (pb_include/'google/protobuf/message.h').is_file() and pb_library.is_file(),'Original generator needs Clang and installed protobuf compiler/headers/library')
        root=deps/'source/system/tools/sysprop';base=snapshot/'source/system/libbase';log=snapshot/'source/system/logging/liblog';core=snapshot/'source/system/core'
        schema=sources/'source/frameworks/base/libs/hwui/HWUIProperties.sysprop'
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),dependency_source_report_sha256=sha(deps/'report.json'),snapshot_base=read(ROOT/'art/vm/manifest-lock.json')['base'],schema_sha256=sha(schema),compiler={'file':str(Path(compiler).resolve()),'sha256':sha(Path(compiler).resolve()),'version':run([compiler,'--version'],'compiler-version')},protobuf={'protoc_sha256':sha(protoc),'version':run([protoc,'--version'],'protoc-version'),'library_sha256':sha(pb_library)})
        run([protoc,'--cpp_out='+str(generated),'-I',root,root/'sysprop.proto'],'protobuf')
        files=[root/name for name in ['CppMain.cpp','CppGen.cpp','Common.cpp','CodeWriter.cpp']]+[base/name for name in ['file.cpp','logging.cpp','strings.cpp','stringprintf.cpp','posix_strerror_r.cpp','errors_unix.cpp','result.cpp','threads.cpp']]+[log/name for name in ['log_event_list.cpp','log_event_write.cpp','logger_name.cpp','logger_read.cpp','logger_write.cpp','logprint.cpp','properties.cpp','event_tag_map.cpp']]+[snapshot/'source/external/fmtlib/src/format.cc',generated/'sysprop.pb.cc']
        report['sources']=[{'file':str(file),'sha256':sha(file)} for file in files];report['protobuf_header_sha256']=sha(generated/'sysprop.pb.h')
        flags=[compiler,'-std=gnu++20','-O1','-pthread']
        for directory in [root/'include',generated,base/'include',log/'include',core/'libcutils/include',core/'libutils/binder/include',core/'libutils/include',core/'libsystem/include',snapshot/'source/external/fmtlib/include',pb_include]:flags+=['-I',directory]
        binary=out/'sysprop_cpp';run([*flags,*files,pb_library,'-o',binary],'compiler')
        run([binary,'--header-dir',native,'--public-header-dir',public,'--source-dir',native,'--include-name','HWUIProperties.sysprop.h',schema],'generator')
        outputs=[]
        for name in ['HWUIProperties.sysprop.h','HWUIProperties.sysprop.cpp']:
            file=native/name;require(file.is_file() and not file.is_symlink(),'Missing original generated HWUI input');outputs.append({'file':'hwui/'+name,'sha256':sha(file),'bytes':file.stat().st_size})
        report.update(built=True,generator_executed=True,generator={'file':binary.name,'sha256':sha(binary)},outputs=outputs)
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['built','generator_executed','java_executed','ui_verified']}))
if __name__=='__main__':main()
