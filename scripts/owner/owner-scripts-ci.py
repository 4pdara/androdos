"""Runs the owner's scripts from the assembled owner test bundle exactly as the
owner does: Windows PowerShell 5.1 (powershell.exe, not pwsh), -ExecutionPolicy
Bypass -File, from a copy of the bundle in a fresh directory whose path has a
space and Hebrew letters. Until 2026-12-08 these scripts never ran in CI, and
owner-gpu-auto.ps1 never found its window on the owner's PC.

Requires for every run of owner-gpu-auto.ps1 (two apps; automatic selection
on a fresh profile, automatic selection again on that profile, and CPU
selection): the app window was found (among the windows of the engine's own
processes), the run ended by itself with exit 0 after the script closed it,
and the report holds frame_stats, the frame stages (A6, parsed, with the UI
thread, post, present and total measured) and the engine's proof fields (CPU
time, memory). The GPU diagnosis (-Diagnose, and the one embedded in the report)
must list the adapters and the ANGLE display attempts outside and inside the
AppContainer, with WARP initialized on both sides.

Runs owner-reboot-test.ps1 before and after (with -AutoClick: CI cannot click
or restart): both runs find their window and exit 0, the count grows by one
and the app profile is the same. Only `restarted` (a real Windows restart)
cannot hold in CI.

Runs owner-run-apk.ps1 (M3: an APK the owner extracted from their phone) on
the bundle's Markor APK with -AutoClose: the report names the package,
version and hash, the window was found, clicked, keyed and closed, the run
ended cleanly in the AppContainer without network; the script itself holds
no network call.

Runs owner-run-apk.ps1 on the split fixture's folder (base.apk with its
density, language, x86_64 ABI and feature splits): the engine installs the
set (its four split names), the app runs to a clean close in its
AppContainer; and on base.apk followed by its splits without the ABI split
the base requires: the report names PackageManager's refusal
(INSTALL_FAILED_MISSING_SPLIT) and no window opened.

Every report and log the owner would send must hold no user name, computer
name, user profile path or data root path."""
import argparse,ctypes,json,os,platform,re,shutil,subprocess,sys,time
from pathlib import Path

# The split fixture's splits (scripts/split-apk-fixture.py), beside base.apk.
SPLIT_FILES=['split_config.iw.apk','split_config.mdpi.apk','split_config.x86_64.apk','split_feature.apk']

def require(ok,message):
    if not ok:raise RuntimeError(message)

def short_path(path):
    buffer=ctypes.create_unicode_buffer(32768)
    n=ctypes.windll.kernel32.GetShortPathNameW(str(path),buffer,32768)
    return buffer.value if 0<n<32768 else str(path)

def private_strings():
    """Strings that identify this user or machine, in every spelling a log could use."""
    values=set()
    for name in ('USERNAME','COMPUTERNAME'):
        v=os.environ.get(name)
        if v and len(v)>=3:values.add(v)
    for name in ('USERPROFILE','LOCALAPPDATA','APPDATA','TEMP'):
        v=os.environ.get(name)
        if not v:continue
        for form in {v,short_path(v)}:
            values.add(form);values.add(form.replace('\\','/'))
            if len(form)>2 and form[1]==':':values.add(form[2:]);values.add(form[2:].replace('\\','/'))
    return sorted(values,key=len,reverse=True)

def leaks(text,secrets):
    low=text.lower()
    return sorted({s for s in secrets if s.lower() in low})

def owner_environment():
    """Closer to the environment a user's Windows PowerShell starts with:
    CI steps run under PowerShell 7, whose PSModulePath this process
    inherits; a console opened from Explorer has none from PowerShell 7.
    (The scripts themselves no longer depend on it: they hash with .NET,
    since Get-FileHash, a script function of Windows PowerShell's Utility
    module, was still not found in CI, run 48203439243.)"""
    env=dict(os.environ);env.pop('PSModulePath',None);return env

def powershell(script,args,timeout):
    command=['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',str(script)]+args
    started=time.time()
    proc=subprocess.run(command,capture_output=True,timeout=timeout,cwd=str(script.parent),env=owner_environment())
    out=proc.stdout.decode('utf-8','replace');err=proc.stderr.decode('utf-8','replace')
    return {'args':args,'exit':proc.returncode,'seconds':round(time.time()-started,1),'stdout_tail':out[-3000:],'stderr_tail':err[-3000:]}

def read_json(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))

def check_diagnosis(d,what):
    require(isinstance(d,dict) and d.get('schema')==1,'%s: no GPU diagnosis: %r'%(what,d))
    for side in ('outside','inside'):
        s=d.get(side) or {}
        require('error' not in s,'%s: the %s diagnosis failed: %r'%(what,side,s))
        require(s.get('appcontainer') is (side=='inside'),'%s: the %s diagnosis ran in the wrong token: %r'%(what,side,s.get('appcontainer')))
        require(s.get('adapters'),'%s: no adapter listed %s'%(what,side))
        require((s.get('angle') or {}).get('load')=='ok','%s: ANGLE did not load %s: %r'%(what,side,s.get('angle')))
        attempts={a['attempt']:a for a in s.get('attempts',[])}
        require(attempts.get('warp',{}).get('result')=='ok' and attempts['warp'].get('context')=='ok','%s: WARP did not open %s: %r'%(what,side,attempts.get('warp')))
        # The LUID request on the Basic Render Driver (CI has no hardware
        # adapter): the owner's hardware request, which must open the adapter it names.
        luid=attempts.get('luid') or attempts.get('luid-basic-render')
        require(luid and luid.get('result')=='ok' and luid.get('luid_match') is True,'%s: the display request by LUID failed %s: %r'%(what,side,luid))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--bundle',required=True);p.add_argument('--output',required=True)
    a=p.parse_args();require(platform.system()=='Windows','Windows required')
    bundle=Path(a.bundle).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    work=Path(os.environ.get('RUNNER_TEMP') or os.environ['TEMP'])/'AndroDos owner bundle שלום'
    shutil.rmtree(work,ignore_errors=True);shutil.copytree(bundle,work)
    secrets=private_strings()
    report={'passed':False,'bundle_files':len([f for f in work.rglob('*') if f.is_file()])}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    try:
        version=subprocess.run(['powershell.exe','-NoProfile','-Command','$PSVersionTable.PSVersion.ToString()'],capture_output=True,text=True,timeout=120,env=owner_environment())
        report['windows_powershell']=version.stdout.strip();save()
        require(report['windows_powershell'].startswith('5.1'),'Windows PowerShell 5.1 required, got %r'%report['windows_powershell'])
        # 1. The GPU diagnosis alone (-Diagnose).
        report['diagnose']=powershell(work/'owner-gpu-auto.ps1',['-Diagnose'],600);save()
        diagnosis_file=work/'owner-gpu-diagnose.json'
        require(report['diagnose']['exit']==0 and diagnosis_file.is_file(),'owner-gpu-auto.ps1 -Diagnose failed: %r'%report['diagnose'])
        diagnosis=read_json(diagnosis_file);shutil.copyfile(diagnosis_file,out/'owner-gpu-diagnose.json')
        check_diagnosis(diagnosis.get('gpu_diagnose'),'-Diagnose')
        report['diagnosis_summary']={side:[{k:x.get(k) for k in ('attempt','result','adapter','luid_match','context')} for x in diagnosis['gpu_diagnose'][side]['attempts']] for side in ('outside','inside')}
        save()
        # 2. The GPU run as the owner runs it (short runs).
        report['gpu_auto']=powershell(work/'owner-gpu-auto.ps1',['-Seconds','5'],2400);save()
        report_file=work/'owner-gpu-report.json'
        require(report_file.is_file(),'owner-gpu-auto.ps1 wrote no report: %r'%report['gpu_auto'])
        gpu=read_json(report_file);shutil.copyfile(report_file,out/'owner-gpu-report.json')
        for f in work.glob('gpu-test-*.log'):shutil.copyfile(f,out/f.name)
        runs=gpu.get('runs') or []
        report['runs']=[{k:r.get(k) for k in ('app','mode','libc','exit','ended_by_itself','window_found','window_seconds','clicks_sent','close_sent','selection_line','frame_stats','frame_stages','passed','cpu_user_ms','peak_working_set_bytes')} for r in runs]
        save()
        require(len(runs)==6 and {(r['app'],r['mode']) for r in runs}=={(x,m) for x in ('com.androdos.resourcefixture','net.gsantner.markor') for m in ('auto','auto-warm','cpu')},'Unexpected runs: %r'%report['runs'])
        for r in runs:
            what='%s %s'%(r['app'],r['mode'])
            require(r.get('window_found') is True and r.get('window_seconds') is not None,'%s: the script did not find the app window'%what)
            require(r.get('close_sent') is True and r.get('ended_by_itself') is True and r.get('exit')==0,'%s: the run did not end by itself with exit 0: %r'%(what,{k:r.get(k) for k in ('close_sent','ended_by_itself','exit')}))
            require(r.get('clicks_sent')==(3 if r['app']=='com.androdos.resourcefixture' else 0),'%s: clicks not sent'%what)
            # The test app over the original libc.so, as CI qualifies it; Markor as CI runs real apps.
            require(r.get('libc')==('original' if r['app']=='com.androdos.resourcefixture' else 'subset'),'%s: unexpected C library %r'%(what,r.get('libc')))
            require(r.get('frame_stats') and re.match(r'ANDRODOS_FRAME_STATS ',r['frame_stats']),'%s: no frame_stats'%what)
            # A6: the frame stages, as the script parsed them (CI draws on the CPU).
            stages=(r.get('frame_stages') or {})
            measured=lambda k:isinstance((stages.get('stages') or {}).get(k),dict) and stages['stages'][k].get('n',0)>0
            require(stages.get('renderer')=='software' and all(measured(k) for k in ('ui','post','present','total')),'%s: frame stages missing: %r'%(what,stages))
            for k in ('passed','app_ran_and_closed','appcontainer','cpu_user_ms','cpu_kernel_ms','wall_ms','peak_working_set_bytes','peak_memory_bytes'):
                require(r.get(k) is not None,'%s: proof field %s missing'%(what,k))
            require(r['passed'] is True and r['app_ran_and_closed'] is True and r['appcontainer']==1,'%s: the engine proof did not pass'%what)
            s=r.get('selection') or {}
            if r['mode']=='cpu':require(s.get('select')=='cpu' and s.get('reason')=='forced-cpu','%s: %r'%(what,r.get('selection_line')))
            else:require(s.get('select')=='cpu' and s.get('reason')=='no-hardware-adapter','%s: CI has no hardware adapter: %r'%(what,r.get('selection_line')))
            require(not r.get('display_errors'),'%s: display errors on CI: %r'%(what,r.get('display_errors')))
        check_diagnosis(gpu.get('gpu_diagnose'),'owner-gpu-report.json')
        # 3. The reboot test's two phases (no restart in CI).
        state=Path(os.environ['LOCALAPPDATA'])/'AndroDos owner test';shutil.rmtree(state,ignore_errors=True)
        report['reboot_before']=powershell(work/'owner-reboot-test.ps1',['before','-AutoClick'],900);save()
        require(report['reboot_before']['exit']==0,'owner-reboot-test.ps1 before failed: %r'%report['reboot_before'])
        report['reboot_after']=powershell(work/'owner-reboot-test.ps1',['after','-AutoClick'],900);save()
        reboot_file=work/'owner-reboot-report.json'
        require(report['reboot_after']['exit']==0 and reboot_file.is_file(),'owner-reboot-test.ps1 after failed: %r'%report['reboot_after'])
        reboot=read_json(reboot_file);shutil.copyfile(reboot_file,out/'owner-reboot-report.json')
        for f in work.glob('engine-*.log'):shutil.copyfile(f,out/('reboot-'+f.name))
        before=reboot['before'];after=reboot['after_run']
        report['reboot']={'restarted':reboot.get('restarted'),'before_window':before['run'].get('window_found'),'after_window':after.get('window_found'),
            'clicks_saved_before':before.get('clicks_saved'),'clicks_after_restart':reboot.get('clicks_after_restart'),'clicks_saved_after':reboot.get('clicks_saved_after')}
        save()
        require(before['run'].get('window_found') is True and after.get('window_found') is True,'The reboot script did not find the app window')
        require(before['run']['exit']==0 and after['exit']==0,'A reboot-test run failed')
        require(before.get('clicks_saved')=='clicks=1' and reboot.get('clicks_after_restart')=='clicks=1' and reboot.get('clicks_saved_after')=='clicks=2','The count did not carry over: %r'%report['reboot'])
        require(after['proof']['appcontainer']==1 and after['proof']['data_existing'] is True and after['proof']['profile_sid']==before['run']['proof']['profile_sid'],'The reboot test lost the app profile or data')
        require(reboot.get('restarted') is False and reboot.get('passed') is False,'CI cannot restart: the report must say so')
        shutil.rmtree(state,ignore_errors=True)
        # 5. M3: an APK the owner extracted from their own phone, run with
        # owner-run-apk.ps1 (here the bundle's pinned Markor APK, as if extracted).
        # The script must open no network connection itself and grant the app none.
        script=work/'owner-run-apk.ps1';text=script.read_text(encoding='utf-8-sig').lower()
        network=[w for w in ('invoke-webrequest','invoke-restmethod','webclient','httpclient','webrequest','bitstransfer','net.sockets','tcpclient','curl','wget','iwr ','irm ','upload') if w in text.replace('never uploads anything','').replace('uploaded = $false','')]
        require(not network,'owner-run-apk.ps1 must not reach the network: %r'%network)
        apks=sorted(work.glob('apps/net.gsantner.markor_*.apk'));require(len(apks)==1,'The bundle has no Markor APK')
        shutil.rmtree(Path(os.environ['LOCALAPPDATA'])/'AndroDos owner apps',ignore_errors=True)
        report['owner_apk']=powershell(script,['-Apk',str(apks[0]),'-AutoClose','15','-Fresh'],900);save()
        apk_file=work/'owner-apk-report.json'
        require(report['owner_apk']['exit']==0 and apk_file.is_file(),'owner-run-apk.ps1 failed: %r'%report['owner_apk'])
        apk_report=read_json(apk_file);shutil.copyfile(apk_file,out/'owner-apk-report.json')
        import hashlib
        report['owner_apk_summary']={k:apk_report.get(k) for k in ('passed','package','version_code','abi_class','window_found','window_seconds','first_frame_ms','input_sent','close_sent','exit','internet','uploaded','activity_result','gpu_selection')}
        save()
        require(apk_report.get('package')=='net.gsantner.markor' and str(apk_report.get('version_code'))=='164' and apk_report.get('abi_class')=='java','owner-run-apk.ps1 misread the APK: %r'%report['owner_apk_summary'])
        require(apk_report.get('apk_sha256')==hashlib.sha256(apks[0].read_bytes()).hexdigest(),'owner-run-apk.ps1 reported another APK hash')
        require(apk_report.get('passed') is True and apk_report.get('window_found') is True and apk_report.get('input_sent') is True and apk_report.get('close_sent') is True and apk_report.get('exit')==0,
            'owner-run-apk.ps1 did not run the app to a clean close: %r'%report['owner_apk_summary'])
        proof=apk_report.get('proof') or {}
        require(proof.get('appcontainer')==1 and proof.get('internet_capability') is False and apk_report.get('internet') is False and apk_report.get('uploaded') is False,'owner-run-apk.ps1: AppContainer or network state wrong: %r'%proof)
        require(apk_report.get('first_frame_ms') is not None and isinstance(apk_report.get('dex_markers'),dict),'owner-run-apk.ps1: report incomplete')
        shutil.rmtree(Path(os.environ['LOCALAPPDATA'])/'AndroDos owner apps',ignore_errors=True)
        # 6. Split APK install (art/framework/SPLIT-APK.md): the split fixture's
        # folder (base.apk and four splits, as a phone stores an app installed
        # from Google Play) runs to a clean close; base.apk named with its
        # splits but without the ABI split the base requires is refused, and
        # the report says so with PackageManager's status.
        folder=work/'apps'/'split-fixture'
        require(sorted(f.name for f in folder.glob('*.apk'))==['base.apk']+SPLIT_FILES,'The bundle has no split fixture set')
        report['owner_split']=powershell(script,['-Apk',str(folder),'-AutoClose','15','-Fresh'],900);save()
        require(report['owner_split']['exit']==0 and apk_file.is_file(),'owner-run-apk.ps1 failed on the split folder: %r'%report['owner_split'])
        split_report=read_json(apk_file);shutil.copyfile(apk_file,out/'owner-apk-split-report.json')
        report['owner_split_summary']={k:split_report.get(k) for k in ('passed','package','version_code','splits','split_install','installed_splits','install_refused','split_abis','abi_class','window_found','input_sent','close_sent','exit','native_libraries_loaded')}
        save()
        require(split_report.get('package')=='com.androdos.splitfixture' and str(split_report.get('version_code'))=='7','owner-run-apk.ps1 misread the split base: %r'%report['owner_split_summary'])
        require(sorted(split_report.get('splits') or [])==SPLIT_FILES and split_report.get('split_install') is True and split_report.get('split_abis')==['x86_64'] and split_report.get('abi_class')=='x86_64',
            'owner-run-apk.ps1 did not report the splits: %r'%report['owner_split_summary'])
        require(split_report.get('installed_splits')==['config.iw','config.mdpi','config.x86_64','feature'] and split_report.get('install_refused') is None,
            'The engine did not install the split set: %r'%report['owner_split_summary'])
        require(split_report.get('passed') is True and split_report.get('window_found') is True and split_report.get('input_sent') is True and split_report.get('close_sent') is True and split_report.get('exit')==0,
            'owner-run-apk.ps1 did not run the split app to a clean close: %r'%report['owner_split_summary'])
        require((split_report.get('proof') or {}).get('appcontainer')==1,'owner-run-apk.ps1: the split app ran outside its AppContainer')
        shutil.rmtree(Path(os.environ['LOCALAPPDATA'])/'AndroDos owner apps',ignore_errors=True)
        paths=[str(folder/'base.apk')]+[str(folder/f) for f in SPLIT_FILES if f!='split_config.x86_64.apk']
        report['owner_split_refused']=powershell(script,['-Apk']+paths+['-AutoClose','15','-Fresh'],900);save()
        require(report['owner_split_refused']['exit']==0 and apk_file.is_file(),'owner-run-apk.ps1 failed on split paths: %r'%report['owner_split_refused'])
        refused=read_json(apk_file);shutil.copyfile(apk_file,out/'owner-apk-split-refused-report.json')
        report['owner_split_refused_summary']={k:refused.get(k) for k in ('passed','splits','split_install','install_refused','window_found','exit')}
        save()
        require(refused.get('passed') is False and refused.get('window_found') is False and sorted(refused.get('splits') or [])==[f for f in SPLIT_FILES if f!='split_config.x86_64.apk'],
            'owner-run-apk.ps1 ran a set PackageManager refuses: %r'%report['owner_split_refused_summary'])
        require((refused.get('install_refused') or {}).get('error')=='INSTALL_FAILED_MISSING_SPLIT' and (refused.get('install_refused') or {}).get('message')=='Missing split for com.androdos.splitfixture',
            'owner-run-apk.ps1 did not report the refusal: %r'%report['owner_split_refused_summary'])
        shutil.rmtree(Path(os.environ['LOCALAPPDATA'])/'AndroDos owner apps',ignore_errors=True)
        # 4. Privacy: what the owner sends holds no user name, computer name or path.
        found={}
        for f in sorted(list(work.glob('owner-*.json'))+list(work.glob('gpu-test-*.log'))+list(work.glob('gpu-diagnose.*.log'))+list(work.glob('engine-*.log'))):
            hit=leaks(f.read_text(encoding='utf-8-sig',errors='replace'),secrets)
            if hit:found[f.name]=hit
        report['private_strings_checked']=len(secrets);report['private_strings_found']=found;save()
        require(not found,'Private data in what the owner sends: %r'%found)
        report['passed']=True;save()
        print(json.dumps({k:report[k] for k in ('passed','windows_powershell','runs','reboot','diagnosis_summary')},indent=1,ensure_ascii=False))
    except Exception as error:
        report['error']=str(error);save()
        print(json.dumps(report,indent=1,ensure_ascii=False)[-12000:])
        raise
    finally:
        shutil.rmtree(work,ignore_errors=True)

if __name__=='__main__':main()
