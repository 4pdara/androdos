"""Audit and convert a hash-pinned, uninstrumented framework class library to DEX.

No VM, Activity, UI, installation, or Android compatibility success is asserted.
The ordinary boot jars remain source-built. Published framework build properties
and test runners are never installed into the candidate runtime jar.
"""
from __future__ import annotations
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zipfile

ROOT=Path(__file__).resolve().parents[1]
MAX_ARCHIVE=256*1024*1024
MAX_MEMBER=32*1024*1024
MAX_EXPANDED=768*1024*1024

def require(ok,message):
    if not ok:raise ValueError(message)
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def read(path):return json.loads(path.read_text())
def safe_name(name):
    p=PurePosixPath(name)
    require(name and not p.is_absolute() and p.as_posix()==name.rstrip('/') and '..' not in p.parts
            and '\\' not in name and '\x00' not in name,'Unsafe framework member: '+repr(name))

def class_info(data):
    require(len(data)>=10 and data[:4]==b'\xca\xfe\xba\xbe','Not a Java class')
    count=struct.unpack_from('>H',data,8)[0];cp=[None]*count;offset=10;i=1
    while i<count:
        require(offset<len(data),'Truncated class constant pool')
        tag=data[offset];offset+=1
        if tag==1:
            size=struct.unpack_from('>H',data,offset)[0];offset+=2
            cp[i]=(tag,data[offset:offset+size].decode('utf-8',errors='replace'));offset+=size
        elif tag in (3,4):offset+=4
        elif tag in (5,6):offset+=8;i+=1
        elif tag in (7,8,16,19,20):cp[i]=(tag,struct.unpack_from('>H',data,offset)[0]);offset+=2
        elif tag in (9,10,11,12,17,18):offset+=4
        elif tag==15:offset+=3
        else:raise ValueError('Unsupported Java pool tag: '+str(tag))
        require(offset<=len(data),'Truncated class constant payload');i+=1
    access,this_class,super_class=struct.unpack_from('>HHH',data,offset)
    require(cp[this_class] and cp[this_class][0]==7,'Missing class name')
    name=cp[cp[this_class][1]][1]
    refs=[cp[row[1]][1] for row in cp if row and row[0]==7]
    strings=[row[1] for row in cp if row and row[0]==1]
    return {'name':name,'references':refs,'utf8':strings,'stub_marker':'Stub!' in strings,
            'class_version':struct.unpack_from('>H',data,6)[0]}

def download(spec,destination):
    destination.parent.mkdir(parents=True,exist_ok=True)
    if destination.exists():
        require(destination.is_file() and not destination.is_symlink(),'Invalid framework cache file')
    else:
        temporary=destination.with_suffix(destination.suffix+'.partial')
        # The host answers 429 (rate limit) or 5xx at times: retry with a growing
        # wait; every attempt is checked against the same pinned size and hashes.
        for attempt in range(6):
            try:
                with urllib.request.urlopen(spec['url'],timeout=45) as response,temporary.open('xb') as output:
                    size=0
                    while block:=response.read(1024*1024):
                        size+=len(block);require(size<=spec['bytes']<=MAX_ARCHIVE,'Framework download size limit')
                        output.write(block)
                require(temporary.stat().st_size==spec['bytes'] and sha(temporary)==spec['sha256'],'Framework transport hash mismatch')
                temporary.rename(destination);break
            except urllib.error.HTTPError as error:
                if error.code!=429 and error.code<500 or attempt==5:raise
                time.sleep(30*(attempt+1))
            except urllib.error.URLError:
                if attempt==5:raise
                time.sleep(30*(attempt+1))
            finally:temporary.unlink(missing_ok=True)
    require(destination.stat().st_size==spec['bytes'] and sha(destination)==spec['sha256'],'Changed locked framework input')
    if 'sha512' in spec:require(hashlib.sha512(destination.read_bytes()).hexdigest()==spec['sha512'],'Framework SHA512 mismatch')
    return destination

def audit_runner_references(info,data,lock):
    prefixes=lock['forbidden_runtime_prefixes']
    require(not any(ref.lstrip('[').lstrip('L').startswith(prefix) for ref in info['references'] for prefix in prefixes),
            'Framework requires a test runner: '+info['name'])
    hits={value for value in info['utf8'] for prefix in prefixes if prefix in value or prefix.replace('/', '.') in value}
    if not hits:return None
    allowed=next((row for row in lock.get('absent_runner_detection_checks',[]) if row['class']==info['name']),None)
    require(allowed and hashlib.sha256(data).hexdigest()==allowed['sha256'] and hits==set(allowed['strings']),
            'Unreviewed Framework test-runner string reference: '+info['name'])
    return {'class':info['name'],'sha256':allowed['sha256'],'strings':sorted(hits)}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',required=True);p.add_argument('--java-build',required=True)
    p.add_argument('--cache',required=True);p.add_argument('--java',required=True)
    p.add_argument('--audit-only',action='store_true')
    p.add_argument('--reuse-dex',help='Reuse only checked D8 output after repeating the complete input audit')
    a=p.parse_args();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    report={'status':'blocked','framework_dex_built':False,'art_vm_created':False,'java_executed':False,
            'activity_created':False,'ui_verified':False,'production_configuration':False,
            'runtime_test_runner':False,'commands':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        lock_path=ROOT/'art/framework/inputs.lock.json';lock=read(lock_path)
        report['lock_sha256']=sha(lock_path);report['builder_sha256']=sha(Path(__file__))
        report['provenance_limit']=lock['provenance_limit']
        java_build=Path(a.java_build).resolve();boot=read(java_build/'java-build-report.json')
        require(boot['status']=='passed' and not boot['runtime_api_stubs'],'Source-built boot jars required')
        report['boot_report_sha256']=sha(java_build/'java-build-report.json')
        names=set();library_jars=[]
        for row in boot['libraries']:
            jar=java_build/(row['name']+'.classes.jar')
            require(jar.is_file() and sha(jar)==row['class_jar_sha256'],'Changed original boot class jar')
            library_jars.append(jar)
            with zipfile.ZipFile(jar) as archive:
                names.update(n for n in archive.namelist() if n.endswith('.class'))
        cache=Path(a.cache).resolve()
        artifact=download(lock['artifact'],cache/'android-framework-implementation.jar')
        download(lock['pom'],cache/'android-framework-implementation.pom')
        spec=importlib.util.spec_from_file_location('original_java_build',ROOT/'scripts/art-vm-java.py')
        helpers=importlib.util.module_from_spec(spec);spec.loader.exec_module(helpers)
        selected=[];excluded=[];resource_rows=[];class_rows=[];expanded=0;seen=set();references=set();detection_checks=[]
        with zipfile.ZipFile(artifact) as archive:
            require(len(archive.infolist())<=100000,'Framework archive member count limit')
            for entry in archive.infolist():
                safe_name(entry.filename);require(entry.filename not in seen,'Duplicate framework archive member')
                seen.add(entry.filename);expanded+=entry.file_size
                require(entry.file_size<=MAX_MEMBER and expanded<=MAX_EXPANDED,'Framework expanded size limit')
                require((entry.external_attr>>16)&0o170000!=0o120000,'Framework symlink rejected')
                if entry.is_dir():continue
                name=entry.filename
                if any(name.startswith(prefix) for prefix in lock['forbidden_runtime_prefixes']):
                    raise ValueError('Test runner present in runtime candidate: '+name)
                if name.endswith('.class'):
                    if name in names or name=='module-info.class':excluded.append(name);continue
                    data=archive.read(entry);info=class_info(data)
                    require(info['name']+'.class'==name,'Framework descriptor/path mismatch')
                    detection=audit_runner_references(info,data,lock)
                    if detection:detection_checks.append(detection)
                    references.update(info['references'])
                    class_rows.append({'name':info['name'],'sha256':hashlib.sha256(data).hexdigest(),
                                       'stub_marker':info['stub_marker'],'class_version':info['class_version']})
                    selected.append((name,data))
                elif (name not in lock['forbidden_resources'] and not name.startswith('META-INF/')
                      and not any(name.startswith(p) for p in lock['forbidden_resource_prefixes'])
                      and not any(name.lower().endswith(p) for p in lock['forbidden_binary_suffixes'])):
                    resource_rows.append((name,archive.read(entry)))
        selected_names={row['name'] for row in class_rows}
        for required in lock['required_classes']:
            require(required in selected_names,'Missing framework implementation: '+required)
            require(not next(row['stub_marker'] for row in class_rows if row['name']==required),'SDK stub in framework anchor: '+required)
        class_jar=out/'framework.classes.jar';helpers.deterministic_jar(class_jar,selected)
        (out/'class-origins.json').write_text(json.dumps(class_rows,indent=2)+'\n')
        report.update(classes=len(selected),excluded_boot_duplicates=len(excluded),resources=len(resource_rows),
            absent_runner_detection_checks=detection_checks,
            runtime_build_properties=False,anchor_classes=lock['required_classes'],
            stub_markers=[row['name'] for row in class_rows if row['stub_marker']],
            class_jar_sha256=sha(class_jar),class_origins_sha256=sha(out/'class-origins.json'))
        save()
        if a.audit_only:report['status']='audited';return
        tools=ROOT/'art/vm/java-inputs.lock.json';d8=next(row for row in read(tools)['files'] if row['id']=='d8')
        d8_path=java_build/'tools'/d8['filename'];require(d8_path.stat().st_size==d8['bytes'] and sha(d8_path)==d8['sha256'],'Changed original D8 compiler')
        dex=out/'dex';dex.mkdir()
        cmd=[str(Path(a.java).absolute()),'-Xmx4g','-Dcom.android.tools.r8.emitRecordAnnotationsInDex',
             '-Dcom.android.tools.r8.emitPermittedSubclassesAnnotationsInDex','-cp',str(d8_path),
             'com.android.tools.r8.D8','--release','--min-api','31','--android-platform-build']
        for jar in library_jars:cmd+=['--lib',str(jar)]
        cmd+=['--output',str(dex),str(class_jar)]
        if a.reuse_dex:
            cached=Path(a.reuse_dex).resolve();previous=read(cached/'report.json')
            require(previous['status']=='built' and previous['framework_dex_built'],'Incomplete cached Framework conversion')
            for key in ['builder_sha256','lock_sha256','boot_report_sha256','class_jar_sha256','class_origins_sha256']:
                require(previous[key]==report[key],'Changed Framework conversion input: '+key)
            require(len(previous['commands'])==1 and previous['commands'][0]['exit']==0,'Incomplete D8 conversion command')
            def conversion_inputs(command):
                result=list(command);require(result.count('--output')==1,'Invalid D8 output option')
                result[result.index('--output')+1]='<dex-output>';result[-1]='<audited-class-jar>'
                return result
            require(conversion_inputs(previous['commands'][0]['command'])==conversion_inputs(cmd),'Changed D8 conversion command')
            expected={row['file'] for row in previous['dex']}
            require(expected and expected=={file.name for file in (cached/'dex').iterdir()},'Unexpected cached DEX members')
            for row in previous['dex']:
                require(re.fullmatch(r'classes(?:[2-9]|[1-9][0-9]+)?\.dex',row['file']),'Unsafe cached DEX name')
                source=cached/'dex'/row['file']
                require(source.is_file() and not source.is_symlink() and source.stat().st_size==row['bytes'] and sha(source)==row['sha256'],'Changed cached DEX output')
                (dex/row['file']).write_bytes(source.read_bytes())
            report['commands']=previous['commands'];report['conversion_reused_from_report_sha256']=sha(cached/'report.json')
            (out/'d8.log').write_text('Reused hash-checked D8 output after full current source/boot audit.\n')
        else:
            result=subprocess.run(cmd,capture_output=True,text=True,timeout=900)
            (out/'d8.log').write_text(result.stdout+result.stderr)
            report['commands'].append({'command':cmd,'exit':result.returncode});save()
            require(result.returncode==0,'Framework D8 conversion failed; see d8.log')
        dex_rows=[];emitted=set();members=[]
        for file in sorted(dex.glob('*.dex')):
            data=file.read_bytes();descriptors=helpers.dex_classes(data)
            require(not emitted.intersection(descriptors),'Duplicate framework DEX class')
            emitted.update(descriptors);members.append((file.name,data))
            dex_rows.append({'file':file.name,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest(),'classes':len(descriptors)})
        require(dex_rows and all('L'+n+';' in emitted for n in selected_names),'Framework DEX lost implementation classes')
        core_descriptors=set()
        for library in boot['libraries']:
            original=java_build/library['file']
            require(sha(original)==library['sha256'],'Changed source-built runtime jar')
            with zipfile.ZipFile(original) as archive:
                for name in archive.namelist():
                    if name.endswith('.dex'):core_descriptors.update(helpers.dex_classes(archive.read(name)))
        require(not emitted.intersection(core_descriptors),'Framework D8 output overrides a core runtime class')
        report['boot_runtime_duplicate_classes']=0
        runtime=out/'runtime';runtime.mkdir()
        jar=runtime/'framework.jar';helpers.deterministic_jar(jar,members+resource_rows)
        report.update(status='built',framework_dex_built=True,dex=dex_rows,
                      output={'file':'runtime/framework.jar','bytes':jar.stat().st_size,'sha256':sha(jar)})
    except BaseException as e:report['error']=str(e);raise
    finally:save()

if __name__=='__main__':main()
