"""M6 installer tests on a clean Windows x64 runner (docs/INSTALLER.md): the
signed installers from installer-build.py, as a user installs them (per user,
silent), on windows-2022 and windows-2025. Writes report.json with passed.

1. Signatures: before the per-run certificate is trusted Setup is not Valid;
   once it is (this runner only), both setups are Valid with the build's signer.
2. Clean install of the previous version: per user (HKCU uninstall entry,
   nothing in HKLM, the program in %LOCALAPPDATA%\\Programs\\AndroDos Engine), the
   installed files are exactly the build manifest's, with its hashes, and every
   signed file and the uninstaller have a Valid signature from the build's signer.
3. The signed resource fixture APK runs through the installed engine with the
   installed run script (owner-run-apk.ps1, Windows PowerShell 5.1) to a clean
   close; the existing checks of run-app decide: passed (AppContainer token
   with the app's SID, the host canary next to its data refused with
   ERROR_ACCESS_DENIED, the app's lifecycle ran and closed), and the report
   says appcontainer 1, host_read -5 (access denied), no internet capability.
   A marker file is then put in the app's data.
4. Upgrade to the candidate: files exactly the candidate's; the fixture runs
   again on its kept data (same AppContainer SID, data_existing, marker intact).
5. Rollback to the previous version: files exactly the previous version's (the
   candidate's extra file removed); the fixture runs on its kept data.
6. Uninstall keeping data (/KEEPDATA): the program, its uninstall entry and
   Start menu folder are gone; the data folder (with the marker) and the app's
   AppContainer profile are all that is left.
7. Install the candidate again over the kept data: the fixture runs on it.
   Then the signed WebView fixture APK runs through the installed engine: the
   engine stages the WebView provider from the installed AndroDos package
   (AndroDosWebView.adpkg, its pinned SHA-256 checked), the original
   WebViewFactory creates the provider (its v2 signing certificate collected
   by PackageParser), WebView2 runs in the app's AppContainer (the job widened
   for it; where the image's WebView2 runtime is below the engine's minimum,
   windows-2022, WebView2 is not started and the job stays at one process),
   and the app closes cleanly with run-app's isolation checks.
8. Uninstall deleting data (/DELETEDATA): nothing is left: every location
   compared with the snapshot taken before step 2 (%LOCALAPPDATA%,
   %LOCALAPPDATA%\\Programs, %LOCALAPPDATA%\\Packages, %APPDATA%, the Start menu,
   the desktop, HKCU\\Software, the HKCU and HKLM uninstall entries and the
   AppContainer profiles in the registry)."""
import argparse,hashlib,importlib.util,json,os,platform,re,secrets,shutil,subprocess,time,winreg
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('owner_ci',ROOT/'scripts/owner/owner-scripts-ci.py');ci=importlib.util.module_from_spec(spec);spec.loader.exec_module(ci)
require=ci.require
APP_ID='{6153C2DA-76DB-4B7D-B624-629A6AA2D247}_is1'
UNINSTALL=r'Software\Microsoft\Windows\CurrentVersion\Uninstall'
MAPPINGS=r'Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppContainer\Mappings'
PACKAGE='com.androdos.resourcefixture'
WEBVIEW_PACKAGE='com.androdos.webviewfixture'
# Files the installed run script writes next to itself (removed by uninstall).
# Also unins000.msg, the uninstaller's messages, which Setup writes beside it (run 49440818756).
RUN_OUTPUT=re.compile(r'^(owner-apk-(report\.json|[\w.]+\.(stdout|stderr)\.log)|unins000\.msg)$')

# The Cert: drive is the Security module's provider: loaded explicitly, as a
# cmdlet's autoload (PKI) does not bring it (run 49437549354).
PRELUDE='Import-Module Microsoft.PowerShell.Security, PKI; '

def sha(path):
    h=hashlib.sha256()
    with open(path,'rb') as f:
        for b in iter(lambda:f.read(1<<20),b''):h.update(b)
    return h.hexdigest()

def subkeys(root,path,view=0):
    try:
        with winreg.OpenKey(root,path,0,winreg.KEY_READ|view) as k:
            return sorted(winreg.EnumKey(k,i) for i in range(winreg.QueryInfoKey(k)[0]))
    except FileNotFoundError:return []

def value(root,path,name):
    try:
        with winreg.OpenKey(root,path) as k:return winreg.QueryValueEx(k,name)[0]
    except FileNotFoundError:return None

def monikers():
    return sorted((value(winreg.HKEY_CURRENT_USER,MAPPINGS+'\\'+k,'Moniker') or k) for k in subkeys(winreg.HKEY_CURRENT_USER,MAPPINGS))

def windows_powershell_environment():
    """Without PSModulePath in any spelling (os.environ's copy has upper-case
    names on Windows), so Windows PowerShell loads its own modules."""
    return {k:v for k,v in os.environ.items() if k.upper()!='PSMODULEPATH'}

def read_log(path):
    if not path.is_file():return ''
    raw=path.read_bytes()
    return raw.decode('utf-16',errors='replace') if raw[:2] in (b'\xff\xfe',b'\xfe\xff') or b'\x00' in raw[:200] else raw.decode('utf-8',errors='replace')

def ls(path):
    return sorted(x.name for x in Path(path).iterdir()) if Path(path).is_dir() else []

def snapshot():
    la=Path(os.environ['LOCALAPPDATA']);ad=Path(os.environ['APPDATA']);up=Path(os.environ['USERPROFILE'])
    return {'localappdata':ls(la),'localappdata_programs':ls(la/'Programs'),'packages':ls(la/'Packages'),'appdata':ls(ad),
            'start_menu':ls(ad/'Microsoft/Windows/Start Menu/Programs'),'desktop':ls(up/'Desktop'),
            'hkcu_software':subkeys(winreg.HKEY_CURRENT_USER,'Software'),'hkcu_uninstall':subkeys(winreg.HKEY_CURRENT_USER,UNINSTALL),
            'hklm_uninstall':subkeys(winreg.HKEY_LOCAL_MACHINE,UNINSTALL,winreg.KEY_WOW64_64KEY)+subkeys(winreg.HKEY_LOCAL_MACHINE,UNINSTALL,winreg.KEY_WOW64_32KEY),
            'appcontainer_profiles':monikers()}

# Other software of the runner image that writes on its own schedule while the
# tests run: Firefox's background tasks made Mozilla in %LOCALAPPDATA%, %APPDATA%
# and HKCU\Software on windows-2025 (run 49442355219). Reported, not counted.
OTHER_SOFTWARE={'mozilla'}
# Windows' own app packages, registered in the background while the tests run
# (Microsoft.SecHealthUI and its VCLibs on windows-2025, run 51009497177). The
# suffix is Microsoft's publisher id; an AndroDos profile is 'androdos.app.*'.
MICROSOFT_PACKAGE='_8wekyb3d8bbwe'
def other_software(kind,name):
    name=name.lower()
    return name in OTHER_SOFTWARE or (kind in ('packages','appcontainer_profiles') and name.startswith('microsoft.') and name.endswith(MICROSOFT_PACKAGE))
OTHER_SEEN={}

def new_entries(before,after):
    made={k:sorted(set(after[k])-set(before[k])) for k in before if set(after[k])-set(before[k])}
    for k,v in made.items():
        for x in v:
            if other_software(k,x):OTHER_SEEN.setdefault(k,set()).add(x)
    made={k:[x for x in v if not other_software(k,x)] for k,v in made.items()}
    return {k:v for k,v in made.items() if v}

def known_folders(left):
    """Splits off Windows' known folders that may first appear here: Packages
    (made with the machine's first AppContainer profile) and an empty Programs
    (the per-user program files folder). Returns (the rest, the known ones)."""
    la=Path(os.environ['LOCALAPPDATA']);known=[]
    for name in ('Packages','Programs'):
        if name in left.get('localappdata',[]) and (name=='Packages' or not any((la/name).iterdir())):known.append(name)
    rest={k:[x for x in v if not (k=='localappdata' and x in known)] for k,v in left.items()}
    return {k:v for k,v in rest.items() if v},known

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--installer',required=True,help='installer-build.py output');p.add_argument('--fixture',required=True,help='The signed resource fixture APK')
    p.add_argument('--webview-fixture',required=True,help='The signed WebView fixture APK')
    p.add_argument('--output',required=True)
    a=p.parse_args();require(platform.system()=='Windows','Windows required')
    src=Path(a.installer).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    release=json.loads((src/'release-manifest.json').read_text());thumbprint=release['signer']['thumbprint']
    previous,candidate=release['installers']
    for inst in (previous,candidate):
        setup=src/inst['file'];require(setup.is_file() and sha(setup)==inst['sha256'],'Changed setup: '+inst['file'])
    apk=Path(a.fixture).resolve();require(sha(apk)==release['fixture_apk_sha256'],'Changed fixture APK')
    wapk=Path(a.webview_fixture).resolve();require(sha(wapk)==release['webview_fixture_apk_sha256'],'Changed WebView fixture APK')
    provider=release['webview_provider']
    cer=src/release['signer']['certificate'];require(sha(cer)==release['signer']['certificate_sha256'],'Changed certificate')
    la=Path(os.environ['LOCALAPPDATA']);program=la/'Programs'/'AndroDos Engine';data=la/'AndroDos Engine';apps=data/'Apps'
    app_data=apps/PACKAGE/'first'/'user'/'0'/PACKAGE
    report={'passed':False,'host':platform.platform(),'windows_powershell':None,'signer_thumbprint':thumbprint,
            'previous':{k:previous[k] for k in ('version','file','sha256')},'candidate':{k:candidate[k] for k in ('version','file','sha256')},'steps':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    def step(name,**fields):report['steps'].append({'step':name,**fields});save()
    def ps(script):
        proc=subprocess.run(['powershell.exe','-NoProfile','-NonInteractive','-Command',PRELUDE+script],capture_output=True,text=True,timeout=600,env=windows_powershell_environment())
        require(proc.returncode==0,'PowerShell failed: %s'%(proc.stdout+proc.stderr)[-2000:])
        lines=[l for l in proc.stdout.splitlines() if l.strip()];return json.loads(lines[-1]) if lines else None
    def signatures(paths):
        listing=out/'signature-paths.json';listing.write_text(json.dumps([str(x) for x in paths]),encoding='utf-8')
        rows=ps("$p = Get-Content -LiteralPath '%s' -Raw | ConvertFrom-Json; ConvertTo-Json -Compress -InputObject @($p | ForEach-Object { $s = Get-AuthenticodeSignature -LiteralPath $_; "
                "[pscustomobject]@{ path = $_; status = $s.Status.ToString(); thumbprint = if ($s.SignerCertificate) { $s.SignerCertificate.Thumbprint } else { $null } } })"%str(listing).replace("'","''"))
        listing.unlink();rows=rows if isinstance(rows,list) else [rows]
        return {r['path']:r for r in rows}
    def run(command,timeout=900):
        started=time.time();proc=subprocess.run(command,capture_output=True,timeout=timeout)
        return proc.returncode,round(time.time()-started,1)
    def install(inst,name):
        log=out/(name+'-setup.log')
        code,seconds=run([str(src/inst['file']),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/LOG='+str(log)])
        require(code==0,'%s: Setup exit %d'%(name,code))
        return verify_installed(inst,name,seconds)
    def verify_installed(inst,name,seconds):
        key=UNINSTALL+'\\'+APP_ID
        location=value(winreg.HKEY_CURRENT_USER,key,'InstallLocation');version=value(winreg.HKEY_CURRENT_USER,key,'DisplayVersion')
        require(location and Path(location).resolve()==program.resolve(),'%s: not installed per user in %s: %r'%(name,program,location))
        require(version==inst['version'],'%s: DisplayVersion %r'%(name,version))
        require(APP_ID not in snapshot()['hklm_uninstall'],'%s: an entry for all users'%name)
        found={f.relative_to(program).as_posix() for f in program.rglob('*') if f.is_file()}
        expected={f['file'] for f in inst['files']}|{'install-manifest.json','unins000.exe','unins000.dat'}
        extra=sorted(x for x in found-expected if not RUN_OUTPUT.match(x));missing=sorted(expected-found)
        require(not extra and not missing,'%s: installed files differ from the manifest: extra %r, missing %r'%(name,extra,missing))
        changed=[f['file'] for f in inst['files'] if sha(program/f['file'])!=f['sha256']]
        require(not changed,'%s: installed files changed: %r'%(name,changed))
        require(json.loads((program/'install-manifest.json').read_text())['files']==inst['files'],'%s: install-manifest.json is not the build manifest'%name)
        # The open source licences, with the FDK AAC licence in full (its terms ask for that).
        notices=(program/'THIRD-PARTY-NOTICES.txt').read_bytes() if (program/'THIRD-PARTY-NOTICES.txt').is_file() else b''
        require(b'Software License for The Fraunhofer FDK AAC Codec Library for Android' in notices and b'Am Wolfsmantel 33' in notices,'%s: the open source licences are not installed'%name)
        signed=[program/f['file'] for f in inst['files'] if f['signed']]+[program/'unins000.exe']
        st=signatures(signed);bad={k:v['status'] for k,v in st.items() if v['status']!='Valid' or v['thumbprint']!=thumbprint}
        require(len(st)==len(signed) and not bad,'%s: signature check failed: %r'%(name,bad))
        shortcuts=ls(Path(os.environ['APPDATA'])/'Microsoft/Windows/Start Menu/Programs/AndroDos Engine')
        require(shortcuts==['Run an Android app (APK).lnk','Uninstall AndroDos Engine.lnk'],'%s: Start menu %r'%(name,shortcuts))
        return {'version':version,'seconds':seconds,'files':len(inst['files']),'signed_valid':len(st),'per_user':True}
    def fixture(name,first):
        r=ci.powershell(program/'owner-run-apk.ps1',['-Apk',str(apk),'-AutoClose','15','-DataRoot',str(apps)],900)
        rep=program/'owner-apk-report.json'
        require(r['exit']==0 and rep.is_file(),'%s: owner-run-apk.ps1 failed: %r'%(name,r))
        x=ci.read_json(rep);shutil.copyfile(rep,out/(name+'-owner-apk-report.json'))
        engine=json.loads((program/('owner-apk-%s.stdout.log'%PACKAGE)).read_text(encoding='utf-8-sig'))
        proof=x.get('proof') or {}
        summary={'passed':x.get('passed'),'package':x.get('package'),'window_found':x.get('window_found'),'exit':x.get('exit'),'appcontainer':proof.get('appcontainer'),
                 'host_read':proof.get('host_read'),'internet_capability':proof.get('internet_capability'),'profile_created':proof.get('profile_created'),
                 'data_existing':proof.get('data_existing'),'profile_sid':engine.get('profile_sid'),'engine_passed':engine.get('passed')}
        require(x.get('package')==PACKAGE and x.get('passed') is True and x.get('window_found') is True and x.get('close_sent') is True and x.get('exit')==0,'%s: the fixture did not run to a clean close: %r'%(name,summary))
        # run-app's own checks (engine/src/sandbox.cpp): AppContainer with the
        # app's SID and the user's file next to the app's data refused.
        require(engine.get('passed') is True and engine.get('product_run') is True and proof.get('appcontainer')==1 and proof.get('host_read')==-5 and proof.get('internet_capability') is False,
                '%s: isolation checks failed: %r'%(name,summary))
        require(proof.get('data_existing') is (not first) and proof.get('profile_created') is first,'%s: data state %r'%(name,summary))
        return summary
    def webview_fixture(name):
        # The installed provider package is the build's (install manifest).
        row=[f for f in candidate['files'] if f['file']=='runtime/system/app/AndroDosWebView/AndroDosWebView.adpkg']
        require(len(row)==1 and sha(program/row[0]['file'])==row[0]['sha256'] and not row[0]['signed'],'%s: the installed WebView provider package %r'%(name,row))
        require(not [f for f in program.rglob('*') if f.suffix.lower()=='.apk'],'%s: an APK is installed'%name)
        r=ci.powershell(program/'owner-run-apk.ps1',['-Apk',str(wapk),'-AutoClose','30','-DataRoot',str(apps)],900)
        rep=program/'owner-apk-report.json'
        require(r['exit']==0 and rep.is_file(),'%s: owner-run-apk.ps1 failed: %r'%(name,r))
        x=ci.read_json(rep);shutil.copyfile(rep,out/(name+'-owner-apk-report.json'))
        engine=json.loads((program/('owner-apk-%s.stdout.log'%WEBVIEW_PACKAGE)).read_text(encoding='utf-8-sig'))
        stderr=program/('owner-apk-%s.stderr.log'%WEBVIEW_PACKAGE);shutil.copyfile(stderr,out/(name+'.stderr.log'))
        lines=read_log(stderr).splitlines()
        proof=x.get('proof') or {};w=engine.get('webview') or proof.get('webview') or {}
        staged=[l for l in lines if l.startswith('ANDRODOS_WEBVIEW_PROVIDER_PACKAGE staged ')]
        read=[l for l in lines if l.startswith('ANDRODOS_WEBVIEW_PROVIDER package=com.androdos.webview apk=system/app/AndroDosWebView/AndroDosWebView.apk signatures=')]
        create=[l for l in lines if l.startswith('ANDRODOS_WEBVIEW_PROVIDER create ')]
        summary={'passed':x.get('passed'),'package':x.get('package'),'window_found':x.get('window_found'),'exit':x.get('exit'),'appcontainer':proof.get('appcontainer'),
                 'host_read':proof.get('host_read'),'engine_passed':engine.get('passed'),'provider_staged':staged[:1],'provider_read':[l.split(' signatures=',1)[1] for l in read][:1],
                 'provider_created':len(create),'webview':{k:w.get(k) for k in ('requested','widened','job_process_limit','allowed_processes','allowed_in_app_container','runtime_version')}}
        require(x.get('package')==WEBVIEW_PACKAGE and x.get('passed') is True and x.get('window_found') is True and x.get('exit')==0,'%s: the WebView fixture did not run to a clean close: %r'%(name,summary))
        require(engine.get('passed') is True and engine.get('product_run') is True and proof.get('appcontainer')==1 and proof.get('host_read')==-5,'%s: isolation checks failed: %r'%(name,summary))
        require(len(staged)==1 and (' sha256=%s'%provider['pinned_sha256']) in staged[0],'%s: the engine did not stage the pinned provider package: %r'%(name,summary))
        require(len(read)==1 and read[0].split(' signatures=',1)[1].startswith('collected=1 '),'%s: the provider\'s signing certificate was not collected: %r'%(name,summary))
        require(len(create)==1 and ' package=com.androdos.webview@1 ' in create[0],'%s: WebViewFactory did not create the provider: %r'%(name,summary))
        old=[l for l in lines if l.startswith('ANDRODOS_WEBVIEW=unavailable reason=runtime-too-old ')]
        if old:
            # The image's WebView2 runtime is below the engine's minimum (the
            # windows-2022 image, as in webview-windows-tests.py): the provider
            # is still staged, read and created; WebView2 is not started and
            # the job stays at one process. Elsewhere WebView2 must run.
            summary['webview2']='runtime-too-old'
            require(w.get('requested') is False and w.get('widened') is False and w.get('job_process_limit')==1 and not w.get('allowed_processes'),
                    '%s: the job changed without a usable runtime: %r'%(name,summary))
            return summary
        summary['webview2']='ran'
        require(w.get('requested') is True and w.get('widened') is True and (w.get('allowed_processes') or 0)>=3 and w.get('allowed_in_app_container')==w.get('allowed_processes'),
                '%s: WebView2 did not run in the app\'s AppContainer: %r'%(name,summary))
        return summary
    snap=None;trusted=False
    try:
        version=subprocess.run(['powershell.exe','-NoProfile','-Command','$PSVersionTable.PSVersion.ToString()'],capture_output=True,text=True,timeout=120,env=windows_powershell_environment())
        report['windows_powershell']=version.stdout.strip();require(report['windows_powershell'].startswith('5.1'),'Windows PowerShell 5.1 required')
        require(not program.exists() and not data.exists() and not any(m.lower().startswith('androdos.app.') for m in monikers()),'Not a clean machine')
        snap=snapshot();(out/'snapshot-before.json').write_text(json.dumps(snap,indent=1)+'\n',encoding='utf-8')
        # 1. Signatures.
        untrusted=signatures([src/candidate['file']])[str(src/candidate['file'])]['status']
        require(untrusted!='Valid','Setup is Valid before its certificate is trusted: %r'%untrusted)
        ps("$null = Import-Certificate -FilePath '%s' -CertStoreLocation Cert:\\LocalMachine\\Root; $null = Import-Certificate -FilePath '%s' -CertStoreLocation Cert:\\LocalMachine\\TrustedPublisher; ConvertTo-Json $true"%(cer,cer))
        trusted=True
        st=signatures([src/previous['file'],src/candidate['file']])
        require(all(v['status']=='Valid' and v['thumbprint']==thumbprint for v in st.values()),'Setup signatures: %r'%st)
        step('signatures',untrusted_status=untrusted,trusted_status=sorted({v['status'] for v in st.values()}))
        # 2-3. Clean install of the previous version; the fixture.
        installed=install(previous,'1-install-previous')
        made=new_entries(snap,snapshot())
        require(made.get('localappdata_programs')==['AndroDos Engine'] and made.get('start_menu')==['AndroDos Engine'] and made.get('hkcu_uninstall')==[APP_ID] and
                set(made)-{'localappdata','localappdata_programs','start_menu','hkcu_uninstall'}==set() and set(made.get('localappdata',[]))<={'Programs'},'Install wrote elsewhere: %r'%made)
        run1=fixture('1-install-previous',True)
        marker=app_data/'androdos-installer-marker.txt';token=secrets.token_hex(16);marker.write_text(token,encoding='ascii')
        step('install previous',install=installed,created=made,fixture=run1)
        # 4. Upgrade.
        installed=install(candidate,'2-upgrade')
        run2=fixture('2-upgrade',False);require(run2['profile_sid']==run1['profile_sid'] and marker.read_text()==token,'Upgrade lost the app data')
        step('upgrade',install=installed,fixture=run2,marker_kept=True)
        # 5. Rollback.
        installed=install(previous,'3-rollback');require(not (program/'docs').exists(),'Rollback left the candidate\'s files')
        run3=fixture('3-rollback',False);require(run3['profile_sid']==run1['profile_sid'] and marker.read_text()==token,'Rollback lost the app data')
        step('rollback',install=installed,fixture=run3,marker_kept=True)
        # 6. Uninstall, keeping data.
        def uninstall(name,flag,decision):
            log=out/(name+'-uninstall.log')
            code,seconds=run([str(program/'unins000.exe'),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/LOG='+str(log),flag])
            require(code==0,'%s: uninstall exit %d'%(name,code))
            deadline=time.time()+180
            while time.time()<deadline and (program.exists() or ('AndroDos data: '+decision) not in read_log(log)):time.sleep(2)
            text=read_log(log)
            require(not program.exists(),'%s: the program folder is still there'%name)
            require(('AndroDos data: '+decision) in text,'%s: the uninstaller did not report "%s"'%(name,decision))
            require(value(winreg.HKEY_CURRENT_USER,UNINSTALL+'\\'+APP_ID,'DisplayVersion') is None,'%s: the uninstall entry is still there'%name)
            return seconds
        seconds=uninstall('4-uninstall-keep','/KEEPDATA','kept')
        left=new_entries(snap,snapshot())
        kept={'localappdata':['AndroDos Engine'],'packages':['androdos.app.'+PACKAGE],'appcontainer_profiles':['androdos.app.'+PACKAGE]}
        # Only the data folder and the app's AppContainer profile (its registry
        # mapping and, where Windows makes one, its Packages folder); Windows'
        # own Packages folder if the first profile created it.
        rest,known=known_folders(left)
        left_cmp={k:[x.lower() for x in v] for k,v in rest.items()}
        require(all(k in kept and v==[x.lower() for x in kept[k]] for k,v in left_cmp.items()) and 'localappdata' in left_cmp and 'appcontainer_profiles' in left_cmp,
                'Uninstall (keep data) left %r; expected only %r'%(left,kept))
        require(marker.read_text()==token,'Uninstall (keep data) changed the app data')
        step('uninstall keeping data',seconds=seconds,left=left,windows_known_folders_created=known,marker_kept=True)
        # 7. Reinstall over the kept data.
        installed=install(candidate,'5-reinstall')
        run5=fixture('5-reinstall',False);require(run5['profile_sid']==run1['profile_sid'] and marker.read_text()==token,'Reinstall did not find the kept data')
        step('reinstall over kept data',install=installed,fixture=run5,marker_kept=True)
        step('webview fixture',webview=webview_fixture('5b-webview'))
        # 8. Uninstall, deleting data: nothing left.
        seconds=uninstall('6-uninstall-delete','/DELETEDATA','deleted')
        after=snapshot();(out/'snapshot-after.json').write_text(json.dumps(after,indent=1)+'\n',encoding='utf-8')
        left=new_entries(snap,after)
        rest,known=known_folders(left)
        require(not rest,'Uninstall (delete data) left %r'%left)
        require(not data.exists() and not program.exists() and not any(m.lower().startswith('androdos.app.') for m in after['appcontainer_profiles']),'Data or profiles left')
        step('uninstall deleting data',seconds=seconds,left=left,windows_known_folders_created=known)
        report['passed']=True
    except Exception as error:
        report['error']=str(error)
        raise
    finally:
        if trusted:
            try:ps("Get-ChildItem Cert:\\LocalMachine\\Root,Cert:\\LocalMachine\\TrustedPublisher | Where-Object Thumbprint -eq '%s' | Remove-Item; ConvertTo-Json $true"%thumbprint)
            except Exception as error:report['cleanup_error']=str(error)
        report['other_software_created']={k:sorted(v) for k,v in OTHER_SEEN.items()}
        save()
        print(json.dumps(report,indent=1,ensure_ascii=False)[-8000:])

if __name__=='__main__':main()
