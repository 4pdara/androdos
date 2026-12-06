"""Require real Framework/APK Activity construction inside Windows AppContainer.

A passing component probe still does not establish lifecycle, rendering or UI.
"""
import os,shutil,argparse,base64,ctypes,hashlib,json,platform,subprocess,zipfile
from pathlib import Path

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def require(v,m):
    if not v:raise RuntimeError(m)
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['engine','native-build','framework','fixtures','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--resources-build')
    p.add_argument('--resource-fixture')
    p.add_argument('--host-build',required=True,help='framework-host-build.py output (AndroDos host services jar)')
    a=p.parse_args();require(platform.system()=='Windows' and platform.machine().lower() in ['amd64','x86_64'],'Actual Windows x64 required')
    engine=Path(a.engine).resolve();native=Path(a.native_build).resolve();framework=Path(a.framework).resolve();fixture=Path(a.fixtures).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    result={'passed':False,'component_probe':True,'ui_verified':False,'ordinary_apk_supported':False,'windows':platform.platform(),'cases':[]}
    def save():(out/'report.json').write_text(json.dumps(result,indent=2)+'\n')
    save()
    try:
        manifest=json.loads((framework/'report.json').read_text());f=framework/manifest['output']['file']
        require(manifest['status']=='built' and manifest['framework_dex_built'] and not manifest['runtime_test_runner'],'Audited implementation candidate required')
        require(f.stat().st_size==manifest['output']['bytes'] and sha(f)==manifest['output']['sha256'],'Changed Framework candidate')
        result['framework_sha256']=sha(f);result['framework_build_report_sha256']=sha(framework/'report.json');result['provenance_limit']=manifest['provenance_limit']
        host=Path(a.host_build).resolve();host_report=json.loads((host/'report.json').read_text());staged_host=native/'runtime/boot/androdos-host.jar'
        require(host_report['status']=='built' and host_report['host_jar_built'] and host_report['framework_build_report_sha256']==sha(framework/'report.json'),'Host services must be built against this Framework conversion')
        require(sha(host/host_report['output']['file'])==host_report['output']['sha256']==sha(staged_host),'Changed AndroDos host services jar')
        result['host_build_report_sha256']=sha(host/'report.json');result['host_jar_sha256']=host_report['output']['sha256']
        bundle=json.loads((native/'report.json').read_text())
        require(bundle['linked'],'Linked native ART required')
        for row in bundle['outputs']:
            require(sha(native/'runtime'/row['file'])==row['sha256'],'Changed native bundle')
        resource_dll=native/'runtime/AndroDosFrameworkResources.dll'
        if a.resources_build:
            resources=Path(a.resources_build).resolve();resource_report=json.loads((resources/'report.json').read_text());resource_file=resources/resource_report['output']['file']
            require(resource_report['linked'] and sha(resource_file)==resource_report['output']['sha256'] and sha(resource_dll)==resource_report['output']['sha256'],'Changed source-built resource provider')
            result['resource_build_report_sha256']=sha(resources/'report.json')
            result['system_fonts_requested']=bool(resource_report.get('system_fonts_requested'))
            result['java_fonts_requested']=bool(resource_report.get('java_fonts_requested'))
            result['java_images_requested']=bool(resource_report.get('java_images_requested'))
            result['java_canvas_requested']=bool(resource_report.get('java_graphics_requested'))
            if result['java_canvas_requested']:
                audit=json.loads((resources/'canvas-jni-audit.json').read_text());require(sha(resources/'canvas-jni-audit.json')==resource_report['canvas_jni_audit_sha256'] and audit['passed'] and audit['native_methods']==((279 if result['java_images_requested'] else 259)+(48 if result['java_fonts_requested'] else 0)+(90 if resource_report.get('render_node_requested') else 0)+(258 if resource_report.get('view_graphics_requested') else 0)),'Changed or incomplete Canvas native audit')
                result['render_node_jni_audited']=bool(resource_report.get('render_node_requested'))
                require(audit['framework_build_report_sha256']==sha(framework/'report.json'),'Mixed Framework classes and Canvas bridge audit')
            result['native_hwui_raster_requested']=bool(resource_report.get('hwui_inputs'))
            result['native_cpu_raster_requested']=bool(resource_report.get('graphics_inputs'))
            provider=ctypes.WinDLL(str(resource_dll),winmode=0x100|0x800)
            register=provider.AndroDosRegisterFrameworkResources;register.argtypes=[ctypes.c_void_p];register.restype=ctypes.c_int
            check=provider.AndroDosCheckFrameworkResources;check.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_char_p];check.restype=ctypes.c_int
            require(register(1)==64 and check(1,b'unused',b'unused')==64,'Ordinary-token resource entry admitted JNI')
            result['cases'].append({'case':'ordinary-token-resource-provider-rejected','passed':True});save()
        else:require(not resource_dll.exists(),'Unverified resource provider in runtime bundle')
        apk=fixture/'java-fixture.apk';m=json.loads((fixture/'manifest.json').read_text())
        require(m['official_apk_v2_verified'] and any(r['file']=='java-fixture.apk' and r['sha256']==sha(apk) for r in m['files']),'Official signed APK required')
        require(bool(a.resource_fixture)==bool(a.resources_build),'Resource JNI qualification requires the resource-bearing signed APK')
        if a.resource_fixture:
            fixture=Path(a.resource_fixture).resolve();m=json.loads((fixture/'report.json').read_text());apk=fixture/'resource-fixture.apk'
            require(m['official_apk_v2_verified'] and m['resources_compiled'] and m['apk']['file']==apk.name and m['apk']['bytes']==apk.stat().st_size and m['apk']['sha256']==sha(apk),'Changed signed resource APK')
            root=Path(__file__).resolve().parents[1];source=root/'samples/art-resource'
            require(sorted(m['sources'],key=lambda row:row['file'])==sorted([{'file':f.relative_to(source).as_posix(),'sha256':sha(f)} for f in source.rglob('*') if f.is_file()],key=lambda row:row['file']),'Changed resource fixture sources')
            require(m['shared_fixture_sources']==[{'file':'samples/art-java/'+n,'sha256':sha(root/'samples/art-java'/n)} for n in ['Bootstrap.java','ProbeActivity.java']],'Changed shared fixture sources')
            require('Verified using v2 scheme (APK Signature Scheme v2): true' in (fixture/'verify.log').read_text(),'Missing official resource APK signature verification')
            if result['java_fonts_requested']:
                lock_file=root/'art/framework/font-data.lock.json';lock=json.loads(lock_file.read_text());fonts=m.get('font_data');require(fonts and fonts['verified'] and fonts['lock_sha256']==sha(lock_file),'Missing checked font fixture')
                require(fonts['files']==[{'asset':r['asset'],'bytes':r['bytes'],'sha256':r['sha256']} for r in lock['files']],'Changed font-data manifest')
                with zipfile.ZipFile(apk) as archive:
                    for row in fonts['files']:
                        name='assets/'+row['asset'];require(archive.namelist().count(name)==1,'Duplicate/missing font asset');data=archive.read(name);require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed signed font asset')
            if result['system_fonts_requested']:
                require(result['java_fonts_requested'],'System font profile requires checked fonts')
                system=native/'runtime/system';require(not system.exists(),'Unexpected preexisting system mount')
                (system/'fonts').mkdir(parents=True);(system/'etc').mkdir()
                staged=[]
                def stage(relative,data):
                    (system/relative).write_bytes(data);staged.append({'file':'system/'+relative,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest()})
                xml=(root/'art/framework/system/fonts.xml').read_bytes()
                stage('etc/fonts.xml',xml);stage('etc/font_fallback.xml',xml)
                with zipfile.ZipFile(apk) as archive:
                    for name,asset in [('Roboto','roboto'),('NotoSansHebrew','notosanshebrew')]:
                        stage('fonts/'+name+'.ttf',archive.read('assets/fonts/'+asset+'/font.ttf'))
                        stage('fonts/'+name+'-OFL.txt',archive.read('assets/fonts/'+asset+'/OFL.txt'))
                result['system_font_files']=staged
            result['resource_fixture_report_sha256']=sha(fixture/'report.json')
        result['apk_sha256']=sha(apk)
        class Stats(ctypes.Structure):
            _fields_=[(n,ctypes.c_uint64) for n in ['version','appcontainer','vm_created','activity_class_resolved','apk_class_resolved','activity_constructed','lifecycle_called','ui_verified','vm_destroyed','failure_line']]
        library=ctypes.WinDLL(str(native/'runtime/AndroDosArtVm.dll'),winmode=0x100|0x800)
        entry=library.AndroDosArtVmFrameworkProbe;entry.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.POINTER(Stats)];entry.restype=ctypes.c_int
        stats=Stats();stats.version=1;status=entry(b'unused',b'unused',ctypes.byref(stats))
        require(status!=0 and stats.appcontainer==stats.vm_created==stats.activity_constructed==0,'Ordinary-token Framework entry admitted a VM')
        result['cases'].append({'case':'ordinary-token-dll-rejected','passed':True});save()
        args=[str(engine),'art-activity-probe',str(native/'runtime'),str(apk),sha(apk),str(f),sha(f)]
        bad=args.copy();bad[-1]='0'*64
        for name,cmd,accept in [('changed-framework-pin-rejected',bad,False),('activity-construction-in-appcontainer',args,True)]:
            proc=subprocess.run(cmd,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240)
            record={'case':name,'exit':proc.returncode,'stdout':proc.stdout,'stderr':proc.stderr};result['cases'].append(record);save()
            (out/(name+'.stdout.log')).write_text(proc.stdout,encoding='utf-8');(out/(name+'.stderr.log')).write_text(proc.stderr,encoding='utf-8')
            print(json.dumps(record),flush=True)
            require((proc.returncode==0)==accept,'Unexpected Framework component result: '+name)
            if not accept:require('digest mismatch' in proc.stderr,'Framework pin rejected for wrong reason')
            else:
                for marker in ['Absent-test-runner-checked','Properties-and-clocks-checked','Main-Looper-prepared','Queue-wait-wake-and-rejections-checked','Local-Binder-AIDL-identity-and-finalizer-checked','Host-service-registry-checked','APK-Activity-constructed']:
                    require('ANDRODOS_FRAMEWORK_STAGE='+marker in proc.stderr,'Missing actual Framework stage: '+marker)
                require('ANDRODOS_FRAMEWORK_PARCEL=primitives-strings-arrays-blob-binder-token-marshall-and-rejections' in proc.stderr,'Missing in-process Parcel proof')
                proof=json.loads(proc.stdout)
                for n in ['passed','component_probe','vm_created','activity_class_resolved','apk_class_resolved','activity_constructed','vm_destroyed','sid_verified_by_parent']:
                    require(proof.get(n) is True,'Missing actual Framework component proof: '+n)
                require(proof['appcontainer']==1 and proof['host_read']==proof['peer_read']==-5 and proof['unlisted_handle_exposed']==0,'Framework isolation failed')
                require(proof['ui_verified'] is False and proof['ordinary_apk_supported'] is False and proof['lifecycle_called'] is False,'Constructor probe claimed an Activity UI')
                require(proof['resources_checked'] is bool(a.resources_build),'Unexpected resource capability result')
                if a.resources_build:
                    require('ANDRODOS_FRAMEWORK_RESOURCE=original-UTF-conversion-exact-length-and-roundtrip' in proc.stderr and 'ANDRODOS_FRAMEWORK_RESOURCE=original-native-resource-name-lookup' in proc.stderr,'Missing exact UTF length and native resource lookup proof')
                    if result['native_cpu_raster_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=Skia-CPU-pixels-clip-transform-alpha-PNG-roundtrip' in proc.stderr,'Missing actual contained native CPU raster proof')
                        result['native_cpu_raster_verified']=True
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=original-Java-Matrix-transform-inverse-RectF-and-rejections' in proc.stderr,'Missing original managed Matrix JNI proof')
                        result['java_geometry_verified']=True
                    if result['native_hwui_raster_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=HWUI-native-Bitmap-Canvas-pixels-clip-transform-alpha' in proc.stderr,'Missing actual contained native HWUI bitmap/canvas proof')
                        result['native_hwui_raster_verified']=True
                    if result['java_canvas_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-Bitmap-Canvas-Paint-and-PNG-all-pixels' in proc.stderr,'Missing signed Java Canvas and independent PNG pixel proof')
                        result['java_canvas_verified']=True
                    if result['java_images_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-BitmapFactory-ImageDecoder-all-pixels-bounds-sampling-and-rejections' in proc.stderr,'Missing signed Java image decoding proof')
                        result['java_images_verified']=True
                    if result['java_fonts_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-font-builders-default-map-Latin-Hebrew-metrics-pixels-and-rejections' in proc.stderr,'Missing actual signed Java font/text proof')
                        result['java_fonts_verified']=True
                    if result['system_fonts_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=original-SystemFonts-XML-files-maps-alias-and-Latin-Hebrew-pixels' in proc.stderr,'Missing actual original system font loading')
                        require('ANDRODOS_FRAMEWORK_SYSTEM=readonly-files-and-font-open-denied' in proc.stderr,'Missing native read-only system ACL proof')
                        require('Failed to open/read system font configurations' not in proc.stderr,'System font XML initialization recovered from an error')
                        result['system_fonts_verified']=True
                    require('ANDRODOS_FRAMEWORK_RESOURCE=original-APK-and-framework-string-OK' in proc.stderr and 'ANDRODOS_FRAMEWORK_STAGE=Original-resource-JNI-checked' in proc.stderr,'Missing actual managed resource JNI proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=APK-generated-ID-and-string-42' in proc.stderr,'Missing APK-defined resource and executed Java ID proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=original-binary-XML-launcher-manifest' in proc.stderr,'Missing actual binary-XML manifest parsing proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=Resources-English-Hebrew-format-and-theme' in proc.stderr,'Missing actual managed Resources locale/format/theme proof')
                result['proof']=proof
        if a.resources_build:
            # A1 steps 3-4 (art/framework/ACTIVITY-HOST.md): the original
            # ActivityThread launches the signed ResourceActivity through the host
            # services and drives it to onDestroy. Required: the exact original
            # callback order, one Application and the activity context (package,
            # APK, the he-IL resource string, files directory). No window is drawn
            # yet (A2), so ui_verified stays false.
            env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='1')
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            lines=[l for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_ACTIVITY_')]
            (out/'activity-host.stderr.log').write_text(proc.stderr,encoding='utf-8')
            (out/'activity-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
            result['activity_host']={'exit':proc.returncode,'lines':lines};save()
            print(json.dumps({'activity_host':result['activity_host']}),flush=True)
            require(proc.returncode==0,'Activity host run failed')
            for marker in ['Original-PackageParser-and-host-services-ready','Original-ActivityThread-constructed','Original-ActivityThread-attached','Main-Looper-finished','Original-lifecycle-and-context-checked']:
                require('ANDRODOS_ACTIVITY_STAGE='+marker in proc.stderr,'Missing Activity host stage: '+marker)
            activity_proof=json.loads(proc.stdout)
            require(activity_proof['passed'] is True and activity_proof['lifecycle_called'] is True,'Activity lifecycle not verified')
            require(activity_proof['ui_verified'] is False and activity_proof['ordinary_apk_supported'] is False,'Activity host claimed a UI')
            require(activity_proof['appcontainer']==1 and activity_proof['host_read']==activity_proof['peer_read']==-5 and activity_proof['unlisted_handle_exposed']==0,'Activity host isolation failed')
            result['activity_lifecycle_verified']=True;save()
            # A2 (art/framework/WINDOW-HOST.md): the same launch with the window
            # presented in a Win32 window. Required: the first frame drawn by the
            # original ViewRootImpl reaches its layer at the display size and the
            # visible window shows it pixel for pixel; a click posted to the
            # window reaches the original button (press and release delivered,
            # finished, handled), its OnClickListener changes the greeting and a
            # redrawn frame shows it; the lifecycle then completes and no window
            # is left; Hebrew text through the input method, Backspace as key
            # events, a desktop resize, hover and wheel, and the desktop's close
            # finishing the activity. All of them make ui_verified true.
            env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='2')
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            window={'exit':proc.returncode,'lines':[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_ACTIVITY_','ANDRODOS_WINDOW_FRAME='))]}
            # The frames as the compositor read them back (half size, grayscale
            # BMP), kept as evidence next to the log.
            bitmaps=[l.split('=',1)[1] for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_WINDOW_FRAME_BMP=')]
            for name,encoded in zip(['window-first-frame.bmp','window-after-click.bmp','window-after-typing.bmp','window-after-keys.bmp'],bitmaps):
                frame=base64.b64decode(encoded,validate=True)
                if frame[:2]==b'BM':(out/name).write_bytes(frame);window[name]=hashlib.sha256(frame).hexdigest()
            (out/'window-host.stderr.log').write_text('\n'.join(l for l in proc.stderr.splitlines() if not l.startswith('ANDRODOS_WINDOW_FRAME_BMP='))+'\n',encoding='utf-8')
            (out/'window-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
            result['window_host']=window;save()
            print(json.dumps({'window_host':window}),flush=True)
            require(proc.returncode==0,'Window host run failed')
            for marker in ['Original-ActivityThread-attached','Main-Looper-finished','Original-lifecycle-and-context-checked','Original-window-first-frame-drawn','Original-window-click-handled','Original-window-Hebrew-text-typed',
                           'Original-window-keys-handled','Original-window-resized','Original-window-hover-and-wheel',
                           'Original-window-closed','Original-window-UI-verified','Framework-threads-quit']:
                require('ANDRODOS_ACTIVITY_STAGE='+marker in proc.stderr,'Missing window host stage: '+marker)
            frames=['window-first-frame.bmp','window-after-click.bmp','window-after-typing.bmp','window-after-keys.bmp']
            require(all(name in window for name in frames) and len({window[name] for name in frames})==4,'Missing distinct window frame evidence')
            window_proof=json.loads(proc.stdout)
            require(window_proof['passed'] is True and window_proof['lifecycle_called'] is True,'Window host lifecycle not verified')
            # The fixture's UI is verified (every window check passed); ordinary
            # APKs are not claimed until the product run mode and real apps pass.
            require(window_proof['ui_verified'] is True and window_proof['ordinary_apk_supported'] is False,'Window host UI not verified')
            require(window_proof['appcontainer']==1 and window_proof['host_read']==window_proof['peer_read']==-5 and window_proof['unlisted_handle_exposed']==0,'Window host isolation failed')
            result['window_click_verified']=True;save()
            # A3: the app runs twice in one AppContainer profile over the same
            # data directory; the first run's click saves state (SharedPreferences
            # and a private file), the second must show it through the app's own
            # context. Required.
            env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='3')
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=480,env=env)
            persistence={'exit':proc.returncode,'lines':[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_ACTIVITY_STAGE','ANDRODOS_ACTIVITY_RESULT','ANDRODOS_PERSISTENCE'))]}
            (out/'persistence-host.stderr.log').write_text('\n'.join(l for l in proc.stderr.splitlines() if not l.startswith('ANDRODOS_WINDOW_FRAME_BMP='))+'\n',encoding='utf-8')
            (out/'persistence-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
            result['persistence_host']=persistence;save()
            print(json.dumps({'persistence_host':persistence},ensure_ascii=False),flush=True)
            require(proc.returncode==0,'Persistence run failed')
            require('ANDRODOS_PERSISTENCE_FIRST_RUN=passed' in proc.stderr and 'ANDRODOS_ACTIVITY_STAGE=Original-app-state-restored' in proc.stderr,'App state not restored')
            persistence_proof=json.loads(proc.stdout)
            require(persistence_proof['passed'] is True and persistence_proof['appcontainer']==1 and persistence_proof['host_read']==persistence_proof['peer_read']==-5,'Persistence isolation failed')
            result['app_state_restored']=True;save()
        result['passed']=True
    except BaseException as e:result['error']=str(e);raise
    finally:
        # Never leave unverified staged files that a later engine run would mount.
        shutil.rmtree(native/'runtime/system',ignore_errors=True);save()
if __name__=='__main__':main()
