#!/usr/bin/env python3
"""Require actual Java from the signed fixture in the Windows engine AppContainer."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess

REPO=Path(__file__).resolve().parents[1]
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def require(ok,message):
    if not ok:raise RuntimeError(message)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['engine','native-build','fixtures','output']:parser.add_argument('--'+name,required=True)
    args=parser.parse_args();require(platform.system()=='Windows' and platform.machine().lower() in ['amd64','x86_64'],'Actual Windows x64 required')
    engine=Path(args.engine).resolve();native=Path(args.native_build).resolve();fixture=Path(args.fixtures).resolve();out=Path(args.output).resolve()
    out.mkdir(parents=True,exist_ok=False);runtime=native/'runtime';bundle=json.loads((native/'report.json').read_text())
    result={'passed':False,'java_execution_proven':False,'windows':platform.platform(),'engine_sha256':digest(engine),
            'native_build_report_sha256':digest(native/'report.json'),
            'native_build_run':os.environ.get('ANDRODOS_NATIVE_BUILD_RUN'),
            'native_build_commit':os.environ.get('ANDRODOS_NATIVE_BUILD_SHA'),'cases':[]}
    def save():(out/'report.json').write_text(json.dumps(result,indent=2)+'\n')
    save()
    try:
        require(bundle['linked'] and bundle['art_vm_created'] is False and bundle['java_executed'] is False,'Build is not runtime proof')
        for row in bundle['outputs']:
            path=runtime/row['file'];require(path.is_file() and not path.is_symlink() and digest(path)==row['sha256'],'Changed Windows native bundle')
        manifest=json.loads((fixture/'manifest.json').read_text())
        require(manifest['official_apk_v2_verified'] is True and len(manifest['certificate_sha256'])==64,'Official signed fixture required')
        for row in manifest['files']:
            path=fixture/row['file'];require(path.parent==fixture and path.stat().st_size==row['bytes'] and digest(path)==row['sha256'],'Changed official fixture')
        for row in manifest['sources']:
            require(digest(REPO/'samples/art-java'/row['file'])==row['sha256'],'Fixture source changed')
        verification=(fixture/'verify.log').read_text()
        require('Verified using v2 scheme (APK Signature Scheme v2): true' in verification,'Official v2 verification evidence missing')
        (out/'official-apksigner.log').write_text(verification)
        (out/'fixture-provenance.json').write_text(json.dumps(manifest,indent=2)+'\n')
        apk=fixture/'java-fixture.apk';apk_hash=digest(apk);result['apk_sha256']=apk_hash;result['certificate_sha256']=manifest['certificate_sha256']
        def run(label,arguments,accepted,reason=None):
            process=subprocess.run([str(engine),*map(str,arguments)],capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=180)
            record={'case':label,'exit':process.returncode,'stdout':process.stdout,'stderr':process.stderr}
            result['cases'].append(record);save()
            (out/(label+'.stdout.log')).write_text(process.stdout,encoding='utf-8')
            (out/(label+'.stderr.log')).write_text(process.stderr,encoding='utf-8')
            print(json.dumps(record),flush=True)
            require((process.returncode==0)==accepted,'Unexpected engine result: '+label)
            if reason:require(reason in process.stderr,'Wrong rejection reason: '+label)
            return process
        run('unsandboxed-worker-rejected',['--internal-java','--sid','invalid'],False,'requires the expected AppContainer token')
        # The DLL's own test export must independently refuse an ordinary token.
        class Stats(ctypes.Structure):
            _fields_=[(name,ctypes.c_uint64) for name in ['version','appcontainer','vm_created','java_executed','answer','add_cases',
                'array_hash_checked','java_exception_checked','non_instantiable_cases','allocated_bytes','gc_requested','vm_destroyed','failure_line']]
        library=ctypes.WinDLL(str(runtime/'AndroDosArtVm.dll'),winmode=0x100|0x800)
        test=library.AndroDosArtVmRunTest;test.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.POINTER(Stats)];test.restype=ctypes.c_int
        stats=Stats();stats.version=1;status=test(b'unused',b'unused',ctypes.byref(stats))
        require(status!=0 and stats.appcontainer==stats.vm_created==stats.java_executed==0 and stats.failure_line!=0,'Unsandboxed DLL test admitted a VM')
        result['cases'].append({'case':'unsandboxed-dll-test-rejected','passed':True,'vm_created':False,'java_executed':False});save()
        run('changed-apk-pin-rejected',['art-java-test',runtime,apk,'0'*64],False,'signed fixture APK digest mismatch')
        process=run('signed-apk-java-in-appcontainer',['art-java-test',runtime,apk,apk_hash],True)
        require('ANDRODOS_JAVA_STDERR=ready' in process.stderr,'Java standard error did not reach the inherited diagnostic pipe')
        require('ANDRODOS_JAVA_STDOUT=ready' in process.stderr and 'ANDRODOS_JAVA_STDOUT' not in process.stdout,
                'Java standard output corrupted or bypassed the private binary report channel')
        require('ANDRODOS_JAVA_NIO=Windows-basic-metadata-checked' in process.stderr,'Missing actual Windows NIO metadata proof')
        result['nio_basic_metadata_verified']=True
        require('ANDRODOS_JAVA_FILES=read-seek-pread-close-quota-and-stale-ID-checked' in process.stderr,'Missing actual owned-file lifetime and I/O proof')
        result['owned_read_only_files_verified']=True
        require('ANDRODOS_JAVA_FILE_STREAMS=available-skip-EOF-range-and-closed-checked' in process.stderr,'Missing original FileInputStream available/skip proof')
        result['file_input_stream_natives_verified']=True
        require('ANDRODOS_JAVA_MAP=read-only-offset-lifetime-quota-and-unowned-unmap-checked' in process.stderr,'Missing actual owned mapping lifetime and rejection proof')
        result['owned_read_only_mappings_verified']=True
        require('ANDRODOS_JAVA_ZIP=high-pointer-zlib-and-raw-roundtrip-corrupt-rejection' in process.stderr,'Missing actual high-address zlib/raw ZIP pointer regression proof')
        result['zip_high_pointer_roundtrip_verified']=True
        require('ANDRODOS_JAVA_DIGEST=source-BC-SHA1-SHA256-match-Windows-CNG' in process.stderr,'Missing source-built Java digest comparison with actual Windows CNG')
        result['source_java_digests_match_windows_cng']=True
        require('ANDRODOS_JAVA_DIRECTORIES=handle-boot-ICU-Unicode-empty-file-missing-and-denied-checked' in process.stderr,'Missing actual handle-based Java directory listing proof')
        result['handle_directory_lists_verified']=True
        result['standard_error_verified']=True
        result['standard_output_separated_from_report']=True
        proof=json.loads(process.stdout)
        for name in ['passed','windows_runtime','independent_engine','trusted_signed_fixture_only','sid_verified_by_parent',
                     'vm_created','java_executed','array_hash_checked','java_exception_checked','gc_requested','vm_destroyed']:
            require(proof.get(name) is True,'Missing actual Java proof: '+name)
        require(proof['apk_sha256']==apk_hash and proof['appcontainer']==1 and proof['answer']==42 and
                proof['dynamic_add_cases']==4 and proof['jni_non_instantiable_cases']==2 and proof['allocated_bytes']==33554432 and
                proof['host_read']==proof['peer_read']==-5 and proof['unlisted_handle_exposed']==0 and
                proof['uses_external_compatibility_engine'] is False,'Incorrect Java/sandbox result')
        result['proof']=proof;result['passed']=result['java_execution_proven']=True
    except BaseException as error:result['error']=str(error);raise
    finally:save()
    print(json.dumps(result))

if __name__=='__main__':main()
