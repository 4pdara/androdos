"""Assembles the owner's test bundle from a qualified Windows CI job: the
engine, the staged runtime (with /system fonts and the original libm.so and libz.so),
the audited Framework, the signed resource fixture APK, the split fixture's
APK set (base.apk and its splits) and the reboot test script; with --angle also ANGLE (libEGL/libGLESv2, checked against its build
report and lock, with its license), one real app's pinned APK and the GPU
selection script (A5 milestone 3: owner-gpu-auto.ps1). Only files the job just
tested are copied; a manifest lists each with its SHA-256. Not a release: a
test package for the owner's own PC."""
import argparse,hashlib,importlib.util,json,shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
def require(v,m):
    if not v:raise RuntimeError(m)
def sha(p):
    h=hashlib.sha256()
    with open(p,'rb') as f:
        for b in iter(lambda:f.read(1<<20),b''):h.update(b)
    return h.hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['engine-dir','runtime','framework','resource-fixture','bionic','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--angle',help='angle-windows-build.py output (the GPU path)')
    p.add_argument('--apps-dir',help='app-windows-run.py output holding the pinned APKs it ran')
    p.add_argument('--app',help='The id of the real app (art/framework/app-probes.lock.json) the GPU script runs')
    p.add_argument('--webview-provider',help='webview-provider-build.py output: the WebView provider in /system (with --webview-bridge)')
    p.add_argument('--webview-bridge',help='webview-bridge-windows-build.py output (AndroDosWebView2.dll and its SDK notice)')
    a=p.parse_args();out=Path(a.output);require(not out.exists(),'Output exists');out.mkdir(parents=True)
    engine=Path(a.engine_dir);(out/'engine').mkdir()
    for f in sorted(engine.iterdir()):
        if f.is_file() and f.suffix.lower() in ('.exe','.dll'):shutil.copy2(f,out/'engine'/f.name)
    require((out/'engine/AndroDos.Engine.exe').is_file(),'Engine missing')
    runtime=Path(a.runtime);require((runtime/'AndroDosArtVm.dll').is_file(),'Runtime missing')
    # The runtime without the tests' /system staging; the bundle stages its
    # own /system with the same checked functions the tests use.
    shutil.copytree(runtime,out/'runtime',ignore=lambda d,names:['system'] if Path(d).resolve()==runtime.resolve() else [])
    spec=importlib.util.spec_from_file_location('tests',ROOT/'scripts/framework-windows-tests.py');tests=importlib.util.module_from_spec(spec);spec.loader.exec_module(tests)
    framework=Path(a.framework);manifest=json.loads((framework/'report.json').read_text());jar=framework/manifest['output']['file']
    require(sha(jar)==manifest['output']['sha256'],'Changed Framework candidate')
    (out/'framework').mkdir();shutil.copy2(jar,out/'framework'/jar.name)
    fixture=Path(a.resource_fixture);report=json.loads((fixture/'report.json').read_text());apk=fixture/report['apk']['file']
    require(report['official_apk_v2_verified'] and sha(apk)==report['apk']['sha256'],'Changed signed resource APK')
    (out/'apps').mkdir();shutil.copy2(apk,out/'apps/resource-fixture.apk')
    tests.stage_system_fonts(out/'runtime/system',apk);tests.stage_system_bionic(out/'runtime/system',Path(a.bionic).resolve())
    if a.webview_provider:
        # WebView (art/framework/WEBVIEW-HOST.md): the provider as the job tested
        # it, and the WebView fixture APK. The WebView2 runtime is Windows'.
        tests.stage_webview_provider(out/'runtime/system',Path(a.webview_provider),Path(a.webview_bridge),framework)
        webview=fixture/'webview';wreport=json.loads((webview/'report.json').read_text());wapk=webview/wreport['apk']['file']
        require(wreport['official_apk_v2_verified'] and sha(wapk)==wreport['apk']['sha256'],'Changed signed WebView fixture APK')
        shutil.copy2(wapk,out/'apps/webview-fixture.apk')
    # Split APK install (art/framework/SPLIT-APK.md): the split fixture's
    # accepted set, a folder as a phone stores an app installed from Google Play.
    split=fixture/'split'
    if (split/'report.json').is_file():
        sreport=json.loads((split/'report.json').read_text())
        require(sreport['official_apk_v2_verified'],'Unverified split fixture')
        (out/'apps/split-fixture').mkdir()
        for row in sreport['sets']['set']:
            f=split/'set'/row['file'];require(sha(f)==row['sha256'],'Changed signed split fixture APK: '+row['file'])
            shutil.copy2(f,out/'apps/split-fixture'/row['file'])
    # An app that installs others (art/framework/INSTALL-HOST.md): the Setup test runs it with the installed AndroDos.
    store=fixture/'location'
    if (store/'report.json').is_file():
        sreport=json.loads((store/'report.json').read_text());row=sreport['apps']['store']
        require(sreport['official_apk_v2_verified'] and sha(store/row['file'])==row['sha256'],'Changed signed store fixture APK')
        shutil.copy2(store/row['file'],out/'apps/store-fixture.apk')
    shutil.copy2(ROOT/'scripts/owner/owner-reboot-test.ps1',out/'owner-reboot-test.ps1')
    require((out/'owner-reboot-test.ps1').read_bytes()[:6].startswith(b'\xef\xbb\xbf') and not (out/'owner-reboot-test.ps1').read_bytes()[3:6]==b'\xef\xbb\xbf','The PowerShell script needs exactly one UTF-8 byte-order mark (Windows PowerShell 5.1; a second one is read as a command)')
    shutil.copy2(ROOT/'docs/OWNER-PC-TEST.md',out/'OWNER-PC-TEST.md')
    # M3 (docs/APP-COMPATIBILITY.md): run an APK the owner extracted from their
    # own phone, with a redacted report; the script never uploads anything.
    shutil.copy2(ROOT/'scripts/owner/owner-run-apk.ps1',out/'owner-run-apk.ps1')
    require((out/'owner-run-apk.ps1').read_bytes()[:6].startswith(b'\xef\xbb\xbf') and not (out/'owner-run-apk.ps1').read_bytes()[3:6]==b'\xef\xbb\xbf','The PowerShell script needs exactly one UTF-8 byte-order mark (Windows PowerShell 5.1; a second one is read as a command)')
    if a.angle:
        # A5 milestone 3: the GPU path as the job tested it, and a real app.
        require(a.apps_dir and a.app,'The GPU script needs a real app (--apps-dir, --app)')
        angle=Path(a.angle);report=json.loads((angle/'report.json').read_text());lock=ROOT/'art/framework/angle-inputs.lock.json'
        require(report['built'] and report['lock_sha256']==sha(lock) and report['angle']==json.loads(lock.read_text())['angle'],'ANGLE must be built from the pinned lock')
        outputs={row['file']:row['sha256'] for row in report['outputs']}
        for name in ['libEGL.dll','libGLESv2.dll']:
            require(sha(angle/name)==outputs[name],'Changed ANGLE output: '+name);shutil.copy2(angle/name,out/'runtime'/name)
        shutil.copy2(angle/'LICENSE',out/'runtime/ANGLE-LICENSE.txt')
        app=[x for x in json.loads((ROOT/'art/framework/app-probes.lock.json').read_text())['apps'] if x['id']==a.app]
        require(len(app)==1,'Unknown app '+str(a.app));app=app[0];apk=Path(a.apps_dir)/app['file']
        require(apk.is_file() and apk.stat().st_size==app['bytes'] and sha(apk)==app['sha256'],'The pinned APK of '+app['id']+' is missing or changed')
        shutil.copy2(apk,out/'apps'/apk.name)
        shutil.copy2(ROOT/'scripts/owner/owner-gpu-auto.ps1',out/'owner-gpu-auto.ps1')
        require((out/'owner-gpu-auto.ps1').read_bytes()[:6].startswith(b'\xef\xbb\xbf') and not (out/'owner-gpu-auto.ps1').read_bytes()[3:6]==b'\xef\xbb\xbf','The PowerShell script needs exactly one UTF-8 byte-order mark (Windows PowerShell 5.1; a second one is read as a command)')
    files=[{'file':f.relative_to(out).as_posix(),'bytes':f.stat().st_size,'sha256':sha(f)} for f in sorted(out.rglob('*')) if f.is_file()]
    (out/'bundle-manifest.json').write_text(json.dumps({'purpose':'AndroDos owner PC test bundle (not a release)','files':files},indent=2)+'\n')
    print(json.dumps({'bundle':str(out),'files':len(files),'megabytes':round(sum(f['bytes'] for f in files)/1048576,1)}))
if __name__=='__main__':main()
