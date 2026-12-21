"""Build and officially sign a resource-bearing Activity fixture, without running it."""
import argparse,atexit,hashlib,json,os,re,shutil,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def font_assets(lock):
    """The font assets of the font data (scripts/framework-font-data.py): the pinned files, then each derived font and its notice."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('framework_font_data',Path(__file__).resolve().parents[1]/'scripts/framework-font-data.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);return module.font_assets(lock)
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
NATIVE=['libfixturenative.so','libfixturemath.so','libfixturezlib.so','libfixturecpp.so','libfixturelibc.so','libfixturesys.so','libfixturetls.so','libfixtureenv.so','libc++_shared.so']
# SQLite as an app bundles it: the amalgamation's defaults, threads, usleep for busy waits.
SQLITE_DEFINES=['-DSQLITE_THREADSAFE=1','-DHAVE_USLEEP=1','-DSQLITE_OMIT_LOAD_EXTENSION']
def sqlite_amalgamation(sources):
    """The directory of sqlite3.c and sqlite3.h in a verified framework-native-sources.py
    --profile sqlite output (art/framework/sqlite-inputs.lock.json: tree hash checked there)."""
    report=json.loads((sources/'report.json').read_text())
    lock=ROOT/'art/framework/sqlite-inputs.lock.json'
    if report.get('verified') is not True or report.get('lock_sha256')!=sha(lock):raise ValueError('Unverified SQLite sources')
    item=next(i for i in json.loads(lock.read_text())['archives'] if i['subdirectory'].startswith('dist/'))
    directory=sources/'source'/item['destination']
    manifest={row['file']:row['sha256'] for row in json.loads((sources/'source-manifest.json').read_text())}
    for name in ('sqlite3.c','sqlite3.h'):
        f=directory/name
        if f.is_symlink() or not f.is_file() or manifest.get(('source/'+item['destination']+'/'+name))!=sha(f):raise ValueError('Changed SQLite amalgamation: '+name)
    return directory
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',required=True);p.add_argument('--font-data')
    p.add_argument('--sqlite-sources',required=True,help='framework-native-sources.py --profile sqlite output: Android\'s own SQLite amalgamation (external/sqlite, pinned), compiled into the fixture\'s native suite')
    p.add_argument('--video-fixtures',required=True,help='media-video-fixture.py --check output: the video clips of media milestone 3 (art/framework/media-video-fixture.lock.json), packed as assets/video')
    a=p.parse_args();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    sdk=Path(os.environ.get('ANDROID_HOME','/usr/local/lib/android/sdk'));candidates=sorted((sdk/'build-tools').glob('*/aapt2'))
    if not candidates:raise ValueError('Official Android build tools required')
    tools=candidates[-1].parent;android=sdk/'platforms/android-35/android.jar'
    if not android.is_file():raise ValueError('Official Android 35 compile-time API required')
    source=ROOT/'samples/art-resource';steps=[];font_data=None;font_directory=None
    if a.font_data:
        font_directory=Path(a.font_data).resolve();font_data=json.loads((font_directory/'report.json').read_text());lock=json.loads((ROOT/'art/framework/font-data.lock.json').read_text())
        if not font_data['verified'] or font_data['lock_sha256']!=sha(ROOT/'art/framework/font-data.lock.json') or font_data['files']!=font_assets(lock):raise ValueError('Changed font-data provenance')
        for row in font_data['files']:
            file=font_directory/'assets'/row['asset']
            if file.is_symlink() or file.stat().st_size!=row['bytes'] or sha(file)!=row['sha256']:raise ValueError('Changed font asset')

    def run(command,label):
        cmd=list(map(str,command));r=subprocess.run(cmd,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=180);(out/(label+'.log')).write_text(r.stdout+r.stderr);steps.append({'command':cmd,'exit':r.returncode})
        if r.returncode:raise RuntimeError(label+': '+(r.stdout+r.stderr)[-4000:])
        return r.stdout+r.stderr
    versions={name:run(cmd,'version-'+name) for name,cmd in [('aapt2',[tools/'aapt2','version']),('d8',[tools/'d8','--version']),('apksigner',[tools/'apksigner','version']),('javac',['javac','-version'])]}
    compiled=out/'compiled-res.zip';generated=out/'generated';generated.mkdir();unsigned=out/'unsigned.apk'
    run([tools/'aapt2','compile','--dir',source/'res','-o',compiled],'compile-resources')
    # assets/media: the media host's test sounds (art/framework/media-fixture.lock.json).
    media_lock=json.loads((ROOT/'art/framework/media-fixture.lock.json').read_text())
    for row in media_lock['files']:
        file=source/'assets/media'/row['file']
        if file.is_symlink() or file.stat().st_size!=row['bytes'] or sha(file)!=row['sha256']:raise ValueError('Changed media fixture asset: '+row['file'])
    if sorted(f.name for f in (source/'assets/media').iterdir())!=sorted(row['file'] for row in media_lock['files']):raise ValueError('Unexpected media fixture assets')
    # assets/video: the clips of media milestone 3, generated in this CI job from
    # synthesized frames by the pinned FFmpeg (art/framework/media-video-fixture.lock.json).
    video_lock=json.loads((ROOT/'art/framework/media-video-fixture.lock.json').read_text());video_dir=Path(a.video_fixtures).resolve()
    video_assets=out/'video-assets';(video_assets/'video').mkdir(parents=True)
    for row in video_lock['files']:
        file=video_dir/row['file']
        if file.is_symlink() or not file.is_file() or file.stat().st_size!=row['bytes'] or sha(file)!=row['sha256']:raise ValueError('Changed video fixture: '+row['file'])
        shutil.copyfile(file,video_assets/'video'/row['file'])
    run([tools/'aapt2','link','-I',android,'--manifest',source/'AndroidManifest.xml','--min-sdk-version','26','--target-sdk-version','35','--java',generated,'-o',unsigned,compiled,'-A',source/'assets','-A',video_assets,*(['-A',font_directory/'assets'] if font_directory else [])],'link-resources')
    run([tools/'aapt2','dump','configurations',unsigned],'resource-configurations')
    classes=out/'classes';classes.mkdir()
    shared=[ROOT/'samples/art-java'/name for name in ['Bootstrap.java','ProbeActivity.java']]
    run(['javac','-source','8','-target','8','-classpath',android,'-d',classes,*sorted(source.glob('*.java')),*shared,*sorted(generated.rglob('*.java'))],'javac')
    dex=out/'dex';dex.mkdir();run([tools/'d8','--min-api','26','--lib',android,'--output',dex,*sorted(classes.rglob('*.class'))],'d8')
    # A4 (art/windows/NDK-HOST.md): an NDK library built with the official
    # NDK for x86_64, stored uncompressed as the platform's installer expects.
    ndks=sorted((sdk/'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not ndks:raise ValueError('Official Android NDK required')
    native=out/'lib/x86_64';native.mkdir(parents=True)
    versions_ndk=run([ndks[-1]/'bin/clang','--version'],'version-ndk-clang')
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android26','-shared','-fPIC','-O2','-Wall','-Werror','-o',native/'libfixturenative.so',source/'jni/fixturenative.c','-llog'],'ndk-fixturenative')
    # The math one links libm.so (on Windows: the original bionic libm built from source).
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android26','-shared','-fPIC','-O2','-Wall','-Werror','-o',native/'libfixturemath.so',source/'jni/fixturemath.c','-lm'],'ndk-fixturemath')
    # The zlib one links libz.so (on Windows: Android's original libz built from source).
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android26','-shared','-fPIC','-O2','-Wall','-Werror','-o',native/'libfixturezlib.so',source/'jni/fixturezlib.c','-lz'],'ndk-fixturezlib')
    # The C++ one links libc++_shared.so, shipped beside it as apps do.
    run([ndks[-1]/'bin/clang++','--target=x86_64-linux-android26','-shared','-fPIC','-O2','-Wall','-Werror','-std=c++17','-o',native/'libfixturecpp.so',source/'jni/fixturecpp.cpp'],'ndk-fixturecpp')
    # A broad slice of the C library, for the original libc.so (A4): API 35 (getrandom, aligned_alloc).
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',native/'libfixturelibc.so',source/'jni/fixturelibc.c'],'ndk-fixturelibc')
    # The kernel interfaces real apps' native code needs (NDK-HOST.md, "Native gaps"): sockets,
    # readiness, record locks with SQLite in WAL mode (Android's own amalgamation, as an app
    # bundles it: default options, threads, usleep), signal handlers. API 35, as the C library suite.
    sqlite=sqlite_amalgamation(Path(a.sqlite_sources).resolve())
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android35','-c','-fPIC','-O2',*SQLITE_DEFINES,'-o',out/'sqlite3.o',sqlite/'sqlite3.c'],'ndk-sqlite3')
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-I',sqlite,'-o',native/'libfixturesys.so',source/'jni/fixturesys.c',out/'sqlite3.o'],'ndk-fixturesys')
    # ELF TLS in an app library (API 35: native TLS, general and local dynamic).
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',native/'libfixturetls.so',source/'jni/fixturetls.c'],'ndk-fixturetls')
    # What native code learns about the host (environ, getenv, getcwd, realpath, readlink of
    # /proc/self/fd, uname, 8.3 short names): HostEnvProbe.java's native half.
    run([ndks[-1]/'bin/clang','--target=x86_64-linux-android35','-shared','-fPIC','-O2','-Wall','-Werror','-Wextra','-o',native/'libfixtureenv.so',source/'jni/fixtureenv.c'],'ndk-fixtureenv')
    cxx_shared=ndks[-1]/'sysroot/usr/lib/x86_64-linux-android/libc++_shared.so'
    if not cxx_shared.is_file():raise ValueError('NDK libc++_shared.so required')
    shutil.copyfile(cxx_shared,native/'libc++_shared.so')
    with zipfile.ZipFile(unsigned,'a',zipfile.ZIP_DEFLATED) as z:z.writestr('classes.dex',(dex/'classes.dex').read_bytes())
    with zipfile.ZipFile(unsigned,'a',zipfile.ZIP_STORED) as z:
        for name in NATIVE:z.write(native/name,'lib/x86_64/'+name)
    with zipfile.ZipFile(unsigned) as z:
        if not all(name in z.namelist() for name in ['AndroidManifest.xml','classes.dex','resources.arsc']):raise ValueError('Missing genuine APK payload')
    aligned=out/'aligned.apk';run([tools/'zipalign','-f','-p','4',unsigned,aligned],'zipalign')
    key=out/'temporary-resource-fixture-key.p12';atexit.register(key.unlink,missing_ok=True)
    run(['keytool','-genkeypair','-keystore',key,'-storetype','PKCS12','-alias','fixture','-storepass','androdos-fixture-only','-keypass','androdos-fixture-only','-keyalg','RSA','-keysize','2048','-validity','3650','-dname','CN=AndroDos Resource Development Fixture'],'keytool')
    apk=out/'resource-fixture.apk'
    run([tools/'apksigner','sign','--ks',key,'--ks-key-alias','fixture','--ks-pass','pass:androdos-fixture-only','--key-pass','pass:androdos-fixture-only','--v1-signing-enabled','false','--v2-signing-enabled','true','--v3-signing-enabled','false','--v4-signing-enabled','false','--out',apk,aligned],'sign')
    verification=run([tools/'apksigner','verify','--verbose','--print-certs',apk],'verify')
    if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:raise ValueError('Official APK v2 verification required')
    certs={v.replace(':','').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})',verification,re.I)}
    if len(certs)!=1 or len(next(iter(certs)))!=64:raise ValueError('Unambiguous fixture signer required')
    report={'official_apk_v2_verified':True,'certificate_sha256':next(iter(certs)),'apk':{'file':apk.name,'bytes':apk.stat().st_size,'sha256':sha(apk)},'package':'com.androdos.resourcefixture','activity':'com.androdos.resourcefixture.ResourceActivity','resources_compiled':True,'art_vm_created':False,'java_executed':False,'lifecycle_called':False,'ui_verified':False,'input_verified':False,'versions':dict(versions,ndk_clang=versions_ndk),'native_libraries':[{'file':'lib/x86_64/'+n,'sha256':sha(native/n)} for n in NATIVE],'sqlite_amalgamation':{'file':'sqlite3.c','sha256':sha(sqlite/'sqlite3.c'),'defines':SQLITE_DEFINES},'steps':steps,'sources':[{'file':str(f.relative_to(source)),'sha256':sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    if font_data:report['font_data']=font_data
    report['shared_fixture_sources']=[{'file':str(f.relative_to(ROOT)),'sha256':sha(f)} for f in shared]
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n');key.unlink();print(json.dumps(report['apk']))
if __name__=='__main__':main()
