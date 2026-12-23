"""M6 release candidate (docs/INSTALLER.md): builds the AndroDos Engine
installer for Windows x64 from the owner bundle of a qualified gate job
(scripts/owner/make-owner-bundle.py), signs it and every binary in it with a
key generated for this run, verifies the signatures and writes a manifest of
every shipped file with its SHA-256.

The payload is the bundle's engine (without its test programs), runtime and
Framework, the run script (scripts/owner/owner-run-apk.ps1), the license and
the open source licences (packaging/THIRD-PARTY-NOTICES.txt).
The WebView provider ships in the engine's own package format
(AndroDosWebView.adpkg, which pins the provider's SHA-256; the engine checks
it before it stages the provider for an app) with its WebView2 bridge, never
as an APK. It ships no APK, no WebView2 runtime, no FFmpeg and no Google
prebuilt: the payload is scanned for them and the build fails if one is found. Every file is checked
against the bundle's manifest (the files the gate job tested) before it is
signed.

Two installers are built from the same payload, a previous version and the
candidate (which adds docs/INSTALLER.md), so the installer tests
(installer-windows-tests.py) can upgrade and roll back between two different
file sets.

Signing: a self-signed code-signing certificate is created in the current
user's store with a non-exportable key, used by signtool for every PE file
(by content: the runtime's JNI libraries are PE files named .so), for the
PowerShell script, for Setup and for the uninstaller (Inno Setup's SignTool),
then deleted with its key. Only the public certificate (.cer) leaves the job.
For the owner's real certificate the signtool command is the only change
(docs/INSTALLER.md, "Signing with the owner's certificate")."""
import argparse,glob,hashlib,json,os,platform,re,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
ISS=ROOT/'packaging/androdos-engine.iss'
SUBJECT='CN=AndroDos CI per-run test signing'
# What the installer must never ship (path, lower case).
DENY=[(re.compile(r'\.apk$'),'APK'),(re.compile(r'(^|/)(msedgewebview2|webview2loader|embeddedbrowserwebview)[^/]*$'),'WebView2 runtime'),
      (re.compile(r'(^|/)microsoft\.webview2\.'),'WebView2 runtime'),(re.compile(r'(^|/)[^/]*(ffmpeg|avcodec|avformat|avutil|avfilter|avdevice|swscale|swresample)[^/]*$'),'FFmpeg'),
      (re.compile(r'(^|/)prebuilts?(/|$)'),'Google prebuilt'),(re.compile(r'(^|/)(gms|gsf|play|vending|chrome|trichrome|webviewgoogle)[^/]*\.(apk|jar|dll|so)$'),'Google prebuilt')]

# The Cert: drive is the Security module's provider: loaded explicitly, as a
# cmdlet's autoload (PKI) does not bring it (run 49437549354).
# The WebView provider (docs/INSTALLER.md "WebView"): its AndroDos package,
# its WebView2 bridge (our code, built with the pinned SDK) and the SDK notice.
PROVIDER_PACKAGE='runtime/system/app/AndroDosWebView/AndroDosWebView.adpkg'
PROVIDER_FILES={PROVIDER_PACKAGE,'runtime/system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll',
                'runtime/system/app/AndroDosWebView/NOTICE.WebView2-SDK.txt'}
PRELUDE='Import-Module Microsoft.PowerShell.Security, PKI; '

def require(ok,message):
    if not ok:raise RuntimeError(message)

def sha(path):
    h=hashlib.sha256()
    with open(path,'rb') as f:
        for b in iter(lambda:f.read(1<<20),b''):h.update(b)
    return h.hexdigest()

def is_pe(path):
    with open(path,'rb') as f:return f.read(2)==b'MZ'

def windows_powershell_environment():
    """The environment without PSModulePath in any spelling: on Windows
    os.environ's copy has upper-case names, so pop('PSModulePath') removed
    nothing and Windows PowerShell loaded PowerShell 7's modules (run 49439263375)."""
    return {k:v for k,v in os.environ.items() if k.upper()!='PSMODULEPATH'}

def pwsh(script,timeout=600):
    """Windows PowerShell 5.1 (as the owner has it); the script's last output line is JSON."""
    # Without PowerShell 7's module path (CI steps run under pwsh): Windows
    # PowerShell then loads its own PKI and Security modules.
    env=windows_powershell_environment()
    proc=subprocess.run(['powershell.exe','-NoProfile','-NonInteractive','-Command',PRELUDE+script],capture_output=True,text=True,timeout=timeout,env=env)
    require(proc.returncode==0,'PowerShell failed (%d): %s'%(proc.returncode,(proc.stdout+proc.stderr)[-3000:]))
    lines=[l for l in proc.stdout.splitlines() if l.strip()]
    return json.loads(lines[-1]) if lines else None

def ps_quote(text):
    return "'"+str(text).replace("'","''")+"'"

def find_signtool():
    found=sorted(glob.glob(os.path.join(os.environ.get('ProgramFiles(x86)',r'C:\Program Files (x86)'),'Windows Kits','10','bin','10.*','x64','signtool.exe')),
                 key=lambda p:[int(x) for x in re.findall(r'\d+',Path(p).parent.parent.name)])
    require(found,'signtool.exe (Windows SDK) not found');return found[-1]

def find_iscc():
    for base in (os.environ.get('ProgramFiles(x86)'),os.environ.get('ProgramFiles')):
        if base and Path(base,'Inno Setup 6','ISCC.exe').is_file():return str(Path(base,'Inno Setup 6','ISCC.exe'))
    raise RuntimeError('Inno Setup 6 (ISCC.exe) not found')

def signatures(paths,thumbprint):
    """Get-AuthenticodeSignature for every path: status and signer."""
    listing=Path(os.environ.get('RUNNER_TEMP') or os.environ['TEMP'])/('androdos-sig-%d.json'%os.getpid())
    listing.write_text(json.dumps([str(p) for p in paths]),encoding='utf-8')
    rows=pwsh("$p = Get-Content -LiteralPath %s -Raw | ConvertFrom-Json; ConvertTo-Json -Compress -InputObject @($p | ForEach-Object { $s = Get-AuthenticodeSignature -LiteralPath $_; "
              "[pscustomobject]@{ path = $_; status = $s.Status.ToString(); thumbprint = if ($s.SignerCertificate) { $s.SignerCertificate.Thumbprint } else { $null } } })"%ps_quote(listing))
    listing.unlink()
    rows=rows if isinstance(rows,list) else [rows]
    return {r['path']:{'status':r['status'],'thumbprint':r['thumbprint']} for r in rows}

def payload_from_bundle(bundle,out,with_docs):
    """Copies the shipped part of the bundle, each file checked against the bundle's manifest."""
    manifest={row['file']:row for row in json.loads((bundle/'bundle-manifest.json').read_text())['files']}
    excluded=[]
    for rel,row in sorted(manifest.items()):
        top=rel.split('/')[0]
        keep=(top=='engine' and not re.match(r'engine/androdos-.*-tests\.exe$',rel)) or top=='framework' or \
             (top=='runtime' and (not rel.startswith('runtime/system/app/') or rel in PROVIDER_FILES))
        if not keep:excluded.append(rel);continue
        src=bundle/rel;require(src.is_file() and src.stat().st_size==row['bytes'] and sha(src)==row['sha256'],'Changed bundle file: '+rel)
        dst=out/rel;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(src,dst)
    require((out/'engine/AndroDos.Engine.exe').is_file() and (out/'runtime/AndroDosArtVm.dll').is_file() and list((out/'framework').glob('*.jar')),'The bundle has no engine, runtime or Framework')
    shutil.copy2(ROOT/'scripts/owner/owner-run-apk.ps1',out/'owner-run-apk.ps1')
    shutil.copy2(ROOT/'LICENSE',out/'LICENSE.txt')
    shutil.copy2(ROOT/'packaging/THIRD-PARTY-NOTICES.txt',out/'THIRD-PARTY-NOTICES.txt')
    if with_docs:(out/'docs').mkdir();shutil.copy2(ROOT/'docs/INSTALLER.md',out/'docs/INSTALLER.md')
    return excluded

def provider_package(path):
    """The provider package's header (engine/src/sandbox.cpp,
    stage_provider_package): its records cover exactly the pinned size and
    what they make has the pinned SHA-256."""
    data=Path(path).read_bytes();lines=data.split(b'\n',2)
    require(lines[0]==b'ANDRODOS-PACKAGE 1','Not an AndroDos package: '+str(path))
    head=lines[1].decode('ascii').split()
    require(len(head)==10 and head[0::2]==['package','output','bytes','sha256','records'] and head[1]=='com.androdos.webview' and head[3]=='AndroDosWebView.apk','Provider package header: %r'%head)
    total,pinned,count=int(head[5]),head[7],int(head[9]);at=len(lines[0])+len(lines[1])+2;covered=0;names=[]
    for _ in range(count):
        end=data.index(b'\n',at);n,name=data[at:end].decode('ascii').split(' ',1);covered+=int(n);names.append(name);at=end+1
    require(covered==total and len(data)-at==total and hashlib.sha256(data[at:]).hexdigest()==pinned,'The provider package does not match its pinned SHA-256')
    return {'package':head[1],'pinned_sha256':pinned,'pinned_bytes':total,'records':count,
            'dex':[x[6:] for x in names if x.startswith('entry:') and x.endswith('.dex')],'resources':'entry:resources.arsc' in names}

def deny_scan(folder):
    hits=[]
    for f in sorted(folder.rglob('*')):
        rel=f.relative_to(folder).as_posix().lower()
        for pattern,what in DENY:
            if pattern.search(rel):hits.append({'file':rel,'what':what})
        if f.suffix.lower()=='.adpkg' and rel!=PROVIDER_PACKAGE.lower():hits.append({'file':rel,'what':'package other than the WebView provider'})
        if f.is_file() and f.stat().st_size>=4:
            with open(f,'rb') as h:head=h.read(4)
            if head==b'PK\x03\x04' and (f.suffix.lower() not in ('.jar',)):hits.append({'file':rel,'what':'archive (possible APK)'})
    return hits

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--bundle',required=True,help='The owner bundle (androdos-owner-test-bundle artifact)')
    p.add_argument('--output',required=True);p.add_argument('--fixture-output',required=True,help='The signed fixture APK for the installer tests (never shipped)')
    p.add_argument('--previous-version',default='0.2.0.11');p.add_argument('--version',default='0.2.0.12')
    a=p.parse_args();require(platform.system()=='Windows','Windows required')
    bundle=Path(a.bundle).resolve();out=Path(a.output).resolve();require(not out.exists(),'Output exists');out.mkdir(parents=True)
    work=Path(os.environ.get('RUNNER_TEMP') or os.environ['TEMP'])/'androdos-installer-build';shutil.rmtree(work,ignore_errors=True);work.mkdir()
    report={'passed':False,'bundle_files':None,'versions':[]}
    def save():(out/'build-report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    thumbprint=None;trusted=False
    try:
        # The fixture the tests run through the installed engine: the bundle's
        # signed resource fixture, as the gate job verified it.
        rows={r['file']:r for r in json.loads((bundle/'bundle-manifest.json').read_text())['files']}
        report['bundle_files']=len(rows)
        apk=bundle/'apps/resource-fixture.apk';require(apk.is_file() and sha(apk)==rows['apps/resource-fixture.apk']['sha256'],'Changed fixture APK')
        fixture=Path(a.fixture_output);fixture.mkdir(parents=True);shutil.copy2(apk,fixture/'resource-fixture.apk')
        report['fixture_apk_sha256']=rows['apps/resource-fixture.apk']['sha256']
        # The WebView fixture (tests only, never shipped): WebView through the
        # installed engine and its provider package.
        wapk=bundle/'apps/webview-fixture.apk';require(wapk.is_file() and sha(wapk)==rows['apps/webview-fixture.apk']['sha256'],'Changed WebView fixture APK')
        shutil.copy2(wapk,fixture/'webview-fixture.apk');report['webview_fixture_apk_sha256']=rows['apps/webview-fixture.apk']['sha256']
        require(PROVIDER_FILES<=set(rows),'The bundle has no WebView provider package')
        report['webview_provider']=provider_package(bundle/PROVIDER_PACKAGE)
        signtool=find_signtool();iscc=find_iscc();report['signtool']=signtool;report['iscc']=iscc
        # The per-run key: non-exportable, in the current user's store only.
        cer=out/'androdos-ci-signing.cer'
        cert=pwsh("$c = New-SelfSignedCertificate -Type CodeSigningCert -Subject %s -CertStoreLocation Cert:\\CurrentUser\\My -KeyExportPolicy NonExportable "
                  "-KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(30); "
                  "$null = Export-Certificate -Cert $c -FilePath %s -Type CERT; "
                  "ConvertTo-Json -Compress @{ thumbprint = $c.Thumbprint; subject = $c.Subject; not_after = $c.NotAfter.ToString('o')}"%(ps_quote(SUBJECT),ps_quote(cer)))
        thumbprint=cert['thumbprint'];require(re.fullmatch(r'[0-9A-F]{40}',thumbprint or ''),'No certificate')
        report['signer']={'subject':cert['subject'],'thumbprint':thumbprint,'not_after':cert['not_after'],'certificate':cer.name,'certificate_sha256':sha(cer),'key':'generated in this job, non-exportable, deleted after signing'}
        save()
        sign=[signtool,'sign','/fd','SHA256','/sha1',thumbprint,'/s','My','/d','AndroDos Engine']
        # Trust the per-run certificate on this machine only while verifying
        # (a CI runner is an administrator and is discarded after the job).
        pwsh("$null = Import-Certificate -FilePath %s -CertStoreLocation Cert:\\LocalMachine\\Root; $null = Import-Certificate -FilePath %s -CertStoreLocation Cert:\\LocalMachine\\TrustedPublisher; ConvertTo-Json $true"%(ps_quote(cer),ps_quote(cer)))
        trusted=True
        for version,with_docs in ((a.previous_version,False),(a.version,True)):
            require(re.fullmatch(r'\d+\.\d+\.\d+\.\d+',version),'Version must be a.b.c.d')
            payload=work/('payload-'+version);payload.mkdir()
            excluded=payload_from_bundle(bundle,payload,with_docs)
            hits=deny_scan(payload);require(not hits,'Forbidden content in the payload: %r'%hits)
            files=sorted(f for f in payload.rglob('*') if f.is_file())
            signed=[f for f in files if is_pe(f) or f.suffix.lower()=='.ps1']
            for f in signed:require(f.suffix.lower() in ('.exe','.dll','.so','.ps1'),'Unexpected PE file type: '+f.name)
            # PE files with signtool; the PowerShell script with PowerShell's own signer.
            pe=[f for f in signed if f.suffix.lower()!='.ps1']
            for i in range(0,len(pe),40):
                proc=subprocess.run(sign+[str(f) for f in pe[i:i+40]],capture_output=True,text=True,timeout=900)
                require(proc.returncode==0,'signtool sign failed: %s'%(proc.stdout+proc.stderr)[-3000:])
            for f in signed:
                if f.suffix.lower()=='.ps1':
                    pwsh("$s = Set-AuthenticodeSignature -LiteralPath %s -Certificate (Get-Item -LiteralPath ('Cert:\\CurrentUser\\My\\' + %s)) -HashAlgorithm SHA256; ConvertTo-Json -Compress $s.Status.ToString()"%(ps_quote(f),ps_quote(thumbprint)))
            script=(payload/'owner-run-apk.ps1').read_bytes()
            require(script[:3]==b'\xef\xbb\xbf' and script[3:6]!=b'\xef\xbb\xbf' and b'# SIG # Begin signature block' in script,'The signed script lost its byte-order mark or has no signature')
            for i in range(0,len(pe),40):
                proc=subprocess.run([signtool,'verify','/pa','/q']+[str(f) for f in pe[i:i+40]],capture_output=True,text=True,timeout=900)
                require(proc.returncode==0,'signtool verify failed: %s'%(proc.stdout+proc.stderr)[-3000:])
            status=signatures(signed,thumbprint)
            bad={k:v for k,v in status.items() if v['status']!='Valid' or v['thumbprint']!=thumbprint}
            require(len(status)==len(signed) and not bad,'Signature check failed: %r'%bad)
            entries=[{'file':f.relative_to(payload).as_posix(),'bytes':f.stat().st_size,'sha256':sha(f),'signed':f in signed} for f in files]
            manifest={'product':'AndroDos Engine','version':version,'signer_thumbprint':thumbprint,'files':entries}
            (payload/'install-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
            # Every file that is not AndroDos' own is in the open source licences it ships with.
            proc=subprocess.run([sys.executable,str(ROOT/'scripts/third-party-notices.py'),'--install-manifest',str(payload/'install-manifest.json')],capture_output=True,text=True,encoding='utf-8',timeout=300)
            require(proc.returncode==0,'The open source licences do not cover the payload: %s'%(proc.stdout+proc.stderr)[-3000:])
            base='AndroDos-Engine-Setup-%s-x64'%version
            command='$q%s$q sign /fd SHA256 /sha1 %s /s My /d $qAndroDos Engine$q $f'%(signtool,thumbprint)
            started=time.time()
            proc=subprocess.run([iscc,'/Q','/DAppVersion='+version,'/DPayload='+str(payload),'/DOutputDir='+str(out),'/DOutputBase='+base,'/Sandrodos='+command,str(ISS)],capture_output=True,text=True,timeout=3600)
            require(proc.returncode==0,'ISCC failed: %s'%(proc.stdout+proc.stderr)[-4000:])
            setup=out/(base+'.exe');require(setup.is_file(),'No setup built')
            st=signatures([setup],thumbprint)[str(setup)]
            require(st['status']=='Valid' and st['thumbprint']==thumbprint,'Setup signature: %r'%st)
            proc=subprocess.run([signtool,'verify','/pa','/q',str(setup)],capture_output=True,text=True,timeout=300)
            require(proc.returncode==0,'signtool verify (Setup) failed: %s'%(proc.stdout+proc.stderr)[-2000:])
            (out/(base+'.install-manifest.json')).write_bytes((payload/'install-manifest.json').read_bytes())
            report['versions'].append({'version':version,'setup':{'file':setup.name,'bytes':setup.stat().st_size,'sha256':sha(setup),'signature':st['status']},
                'compile_seconds':round(time.time()-started,1),'files':len(entries),'signed_files':len(signed),'payload_megabytes':round(sum(e['bytes'] for e in entries)/1048576,1),
                'manifest':base+'.install-manifest.json','excluded_from_bundle':excluded,'forbidden_found':hits})
            save()
        report['passed']=True
    except Exception as error:
        report['error']=str(error);raise
    finally:
        if trusted:
            pwsh("Get-ChildItem Cert:\\LocalMachine\\Root,Cert:\\LocalMachine\\TrustedPublisher | Where-Object Thumbprint -eq %s | Remove-Item; ConvertTo-Json $true"%ps_quote(thumbprint))
        if thumbprint:
            # The private key goes with the certificate; nothing of it is left.
            gone=pwsh("Remove-Item -LiteralPath ('Cert:\\CurrentUser\\My\\' + %s) -DeleteKey; ConvertTo-Json -Compress (-not (Test-Path -LiteralPath ('Cert:\\CurrentUser\\My\\' + %s)))"%(ps_quote(thumbprint),ps_quote(thumbprint)))
            report['private_key_deleted']=gone is True
            if gone is not True:report['passed']=False
        save();shutil.rmtree(work,ignore_errors=True)
        print(json.dumps({k:report.get(k) for k in ('passed','signer','private_key_deleted','error')},indent=1))
    require(report['passed'],'The private key was not deleted')
    # The release manifest: both installers and every file each ships.
    release={'product':'AndroDos Engine','signer':report['signer'],'fixture_apk_sha256':report['fixture_apk_sha256'],
             'webview_fixture_apk_sha256':report['webview_fixture_apk_sha256'],'webview_provider':report['webview_provider'],
             'installers':[{**v['setup'],'version':v['version'],'files':json.loads((out/v['manifest']).read_text())['files']} for v in report['versions']]}
    (out/'release-manifest.json').write_text(json.dumps(release,indent=2)+'\n',encoding='utf-8')

if __name__=='__main__':main()
