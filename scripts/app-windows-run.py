"""Run pinned real third-party APKs with run-app on actual Windows (M2).

Each app in art/framework/app-probes.lock.json is downloaded, checked against
its pinned size and SHA-256, and run by the engine's product mode in its own
persistent AppContainer profile and data directory, as a user would start it.
This process acts as the user from outside the engine: it waits for the
app's Win32 window, captures it (PrintWindow), and closes it. A pass requires
a window whose content is not blank, and an engine exit that reports the
Activity ran and closed inside AppContainer. Nothing here is mocked: the APK
is the published build, run by original ART and the Android Framework.

A5 milestone 3 (art/framework/GPU-HOST.md): with --angle every app runs twice
over a fresh profile and data directory: the default pass (ANDRODOS_GPU unset:
automatic selection, which on the GPU-less runner must select CPU drawing and
draw every frame in software) and a GPU pass (ANDRODOS_GPU=warp: every frame
drawn by HWUI's own GL pipeline over ANGLE D3D11 WARP). Both passes must meet
every check of the app (window, steps, saved data reopened after the restart
simulation, native libraries, boot image and JIT). The report compares their
CPU time, run time and frame times.

A5 stability (docs/validation/windows-gpu-processor-pool-2026-12-09.json): with
--gpu-stress N the GPU pass of each app named (--gpu-stress-apps, default all)
reaches N engine runs: an app with several runs repeats its last one (it
reopens the data the first made), an app with one run repeats its whole pass
over fresh data. Every one of them is a run like the others (every check
applies), and none may end in a native fault; a fault is named with the
builds' code symbols (--symbols, scripts/crash-symbolize.py).
"""
import argparse,hashlib,importlib.util,json,os,platform,shutil,subprocess,tempfile,threading,time,urllib.request
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('framework_windows_tests',ROOT/'scripts/framework-windows-tests.py')
tests=importlib.util.module_from_spec(spec);spec.loader.exec_module(tests)
require,sha=tests.require,tests.sha
SYMBOLIZER=tests.crash_symbols([])  # replaced in main with the builds' symbols
WINDOW_SECONDS=420  # how long a run waits for the app's first window (the M3 matrix sets its own limit)

def fetch(app,target):
    last=None
    for url in app['urls']:
        try:
            urllib.request.urlretrieve(url,target)
            require(target.stat().st_size==app['bytes'] and sha(target)==app['sha256'],'Pinned APK mismatch from '+url)
            return url
        except Exception as error:
            last=error
    raise last

def distinct_colors(bmp):
    """Number of distinct 24-bit colours in a BMP from ProductRunUser.capture (sampled)."""
    data=bmp[54:];return len({data[i:i+3] for i in range(0,len(data)-2,3*7)})

def changed_share(before,after):
    """The share of the sampled pixels that differ between two captures (a new size: all of them)."""
    if before[:54]!=after[:54]:return 1.0
    a,b=before[54:],after[54:];places=range(0,len(a)-2,3*7)
    return round(sum(1 for i in places if a[i:i+3]!=b[i:i+3])/max(1,len(places)),4)

def scenario(steps_in,name,ui,proc,out,composed=False,before=None):
    """User steps (clicks, typed text, keys, waits), each followed by a
    capture of the top app window, found again each time (every activity
    has its own desktop window; dialogs are composited into it)."""
    steps=[]
    for number,step in enumerate(steps_in,1):
        if proc.poll() is not None:steps.append({'step':number,'error':'app ended'});break
        h=ui.window(30)
        if not h:steps.append({'step':number,'error':'no window'});break
        if 'click' in step:ui.click(h,*step['click'],**({'hold':step['hold']} if 'hold' in step else {}))
        if 'drag' in step:ui.drag(h,*step['drag'])
        if 'type' in step:ui.type(h,step['type'])
        if 'key' in step:ui.key(h,step['key'],**({'hold':step['hold']} if 'hold' in step else {}))
        time.sleep(step.get('wait',3))
        h=ui.window(10)
        if not h:steps.append({'step':number,'name':step.get('name'),'error':'no window after the step'});continue
        frame=ui.capture(h,composed);bmp='%s-step%02d-%s.bmp'%(name,number,step.get('name','step'))
        (out/bmp).write_bytes(frame)
        steps.append({'step':number,'name':step.get('name'),'bmp':bmp,'sha256':hashlib.sha256(frame).hexdigest(),'colors':distinct_colors(frame),'size':list(ui.size(h))})
        # How much of the picture this step changed: "changes" in a step asks for at least that share.
        if before is not None:steps[-1]['changed']=changed_share(before,frame)
        if 'changes' in step and steps[-1].get('changed',0)<step['changes']:steps[-1]['error']='the picture changed by %s, not %s'%(steps[-1].get('changed'),step['changes'])
        before=frame
        print(json.dumps({'step':steps[-1]},ensure_ascii=False),flush=True)
    return steps

def run_once(app,number,spec,engine,runtime,apk,framework,root,out,ui,mode='cpu',gpu_built=False,label=''):
    """One engine process of the app over its persistent profile and data.
    mode cpu: the default (automatic selection); gpu: ANDRODOS_GPU=warp."""
    profile='AndroDos.App.'+app['id'];name='%s-%s%srun%d'%(app['id'],label+'-' if label else '','gpu-' if mode=='gpu' else '',number)
    if spec.get('restart'):
        # As after a Windows restart: only the data on disk and the name the
        # profile's SID derives from remain.
        require(tests.delete_app_profile(profile)==0,'Cannot delete the app profile registration')
    record={'run':number,'restart':bool(spec.get('restart'))};started=time.time()
    # ANDRODOS_JIT_CODE_DUMP=1: the app process writes its JIT code to its data
    # directory after its window closed, for the TEB-slot code gate (A6 M-c).
    env=dict(os.environ,ANDRODOS_JIT_CODE_DUMP='1')
    for variable in ('ANDRODOS_GPU','ANDRODOS_GPU_TEST'):env.pop(variable,None)
    if mode=='gpu':env['ANDRODOS_GPU']='warp'
    # A4: the app's native code runs over the original bionic libc.so by default (the gate);
    # the experiment (not a gate) runs it over the fallback, the hand-written subset.
    env.pop('ANDRODOS_BIONIC_LIBC',None)
    # ARM (docs/ARM-TRANSLATION.md): an app that ships both ABIs run by its arm64-v8a code.
    env.pop('ANDRODOS_APP_ABI',None)
    if spec.get('abi'):env['ANDRODOS_APP_ABI']=spec['abi']
    if mode=='subset-libc':env['ANDRODOS_BIONIC_LIBC']='subset'
    composed=mode=='gpu' or bool(spec.get('composed'))  # GPU windows, and web pages (WebView2's own windows), are read as the desktop composed them
    proc=subprocess.Popen([str(engine),'run-app',str(runtime),str(apk),str(framework),sha(framework),str(root),app['id']]+(['--internet'] if spec.get('internet') else []),
        stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,encoding='utf-8',errors='replace',env=env)
    output={}
    readers=[threading.Thread(target=lambda key,stream:output.__setitem__(key,stream.read()),args=(key,stream),daemon=True) for key,stream in [('stdout',proc.stdout),('stderr',proc.stderr)]]
    for reader in readers:reader.start()
    try:
        # The app's window, for up to WINDOW_SECONDS, but not after the engine
        # ended: a run whose app died before showing a window fails at once, naming it.
        h=None;deadline=time.time()+WINDOW_SECONDS
        while not h and time.time()<deadline:
            h=ui.window(min(5,max(1,deadline-time.time())))
            if not h and proc.poll() is not None:
                record['error']='%s: the engine ended (exit %s) before the app showed a window'%(name,proc.returncode);break
        if h:
            record['window_seconds']=round(time.time()-started,1);record['window_size']=list(ui.size(h))
            # The first frame can be a splash or the theme background: keep
            # capturing until the content settles (two equal captures).
            # A screen that never stands still has a shorter limit in its spec.
            frames=[];end=time.time()+spec.get('settle_seconds',180)
            while time.time()<end and proc.poll() is None:
                # An activity can finish and start another (its own desktop
                # window): capture the app's current top window each time.
                time.sleep(10);h=ui.window(10)
                if not h:break
                frame=ui.capture(h,composed);frames.append(frame)
                if len(frames)>=2 and frames[-1]==frames[-2] and distinct_colors(frame)>2:break
            if frames:
                (out/(name+'-window.bmp')).write_bytes(frames[-1])
                record['frames']=len(frames);record['window_bmp']=hashlib.sha256(frames[-1]).hexdigest();record['colors']=distinct_colors(frames[-1])
            record['steps']=scenario(spec.get('scenario',[]),name,ui,proc,out,composed,frames[-1] if frames else None)
            h=ui.window(5) or h
            if proc.poll() is None:ui.close(h)
        proc.wait(timeout=120)
    except subprocess.TimeoutExpired:
        record['timeout']='the app did not end after the window closed'
    except Exception as error:
        # A window that went away mid-capture, a lost UI call: this run
        # fails with the engine's own output kept below.
        record['error']='%s: %s'%(type(error).__name__,error)
    finally:
        if proc.poll() is None:proc.kill();proc.wait()
        for reader in readers:reader.join(30)
    record['exit']=proc.returncode
    stderr=output.get('stderr','');(out/(name+'.stderr.log')).write_text(stderr,encoding='utf-8')
    # A native fault in this run, named (A5 stability).
    record['crash']=SYMBOLIZER[0].crash_report(stderr,SYMBOLIZER[1])
    (out/(name+'.stdout.log')).write_text(output.get('stdout',''),encoding='utf-8')
    record['lines']=[l for l in stderr.splitlines() if l.startswith(('ANDRODOS_APP','ANDRODOS_ACTIVITY_STAGE','ANDRODOS_FRAMEWORK_STAGE'))]
    # A6 M-b: the compiled boot image the engine verified and staged, and the VM used.
    record['boot_image_lines']=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_BOOT_IMAGE')]
    # Media (art/framework/MEDIA-HOST.md): whether the app loaded the media JNI
    # or built MediaCodecList in this run (recorded, not required either way).
    record['media_lines']=[l for l in stderr.splitlines() if l.startswith(('ANDRODOS_MEDIA_JNI','ANDRODOS_MEDIA_CODEC_LIST','ANDRODOS_AUDIO_TRACK'))]
    record['boot_image_used']=any(l.startswith('ANDRODOS_BOOT_IMAGE loaded=1 ') for l in record['boot_image_lines'])
    # A6 M-c: ART's JIT in this run (its own report, the app's methods with JIT code, the code gate).
    record['jit']=tests.jit_record(stderr,Path(root)/app['id']/'first',out,name)
    record.update(tests.start_record(stderr))  # the stages of this start (engine/SHARED-RUNTIME.md)
    try:proof=json.loads(output.get('stdout','') or 'null')
    except ValueError:proof=None
    record['proof']=proof
    # The files the app itself left (names and sizes; WebView2's own store and caches not listed).
    base=Path(root)/app['id'];record['data_files']=[]
    for f in sorted(base.rglob('*')) if base.is_dir() else []:
        parts=f.relative_to(base).parts
        if len(record['data_files'])>=300:break
        if 'app_webview' in parts or 'cache' in parts or 'code_cache' in parts:continue
        try:
            if f.is_file():record['data_files'].append(['/'.join(parts),f.stat().st_size])
        except OSError:pass
    # Resources (measurement, A6): peak memory and CPU of the app process.
    if proof:record['resources']={'peak_memory_mb':round(proof.get('peak_memory_bytes',0)/1048576,1),'peak_working_set_mb':round(proof.get('peak_working_set_bytes',0)/1048576,1),
        'cpu_ms':proof.get('cpu_user_ms',0)+proof.get('cpu_kernel_ms',0),'wall_ms':proof.get('wall_ms'),'window_seconds':record.get('window_seconds')}
    # What the host saw the app do in this run (its own activity launches,
    # documents picked): required and forbidden host calls.
    calls=[c.strip() for l in stderr.splitlines() if l.startswith('ANDRODOS_ACTIVITY_HOST_CALLS=') for c in l.split('=',1)[1].strip('[]').split(',')]
    record['host_calls_ok']=all(any(c.startswith(want) for c in calls) for want in spec.get('expect_host_calls',[])) and \
        not any(c.startswith(bad) for c in calls for bad in spec.get('forbid_host_calls',[]))
    # The app's libraries are unpacked by its first start only (HostNativeLibraries); the ABI may be another one in a later run.
    record['libraries']=[c for c in calls if c.startswith('installer.nativeLibraries ')]
    if number>1 and not spec.get('abi') and any(c.endswith(' unpacked') for c in record['libraries']):
        record['host_calls_ok']=False;record['error']=record.get('error') or name+': a later start unpacked the libraries again: %r'%record['libraries']
    # What the app takes on the disk after this run, by folder (its APKs apart: in the product they are the library's own files).
    disk={}
    for f in base.rglob('*') if base.is_dir() else []:
        try:
            if f.is_file():
                parts=f.relative_to(base).parts
                key='apks' if parts[:2]==('first','app') else 'webview' if 'app_webview' in parts else 'cache' if 'cache' in parts or 'code_cache' in parts else 'libraries' if len(parts)>4 and parts[4]=='lib' else 'other'
                disk[key]=disk.get(key,0)+f.stat().st_size
        except OSError:pass
    record['disk_kb']={k:v//1024 for k,v in sorted(disk.items())}
    # A4: the C library the app's native code ran over (logged by the process), and the
    # system call layer's log in original-libc mode.
    record['bionic_lines']=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_BIONIC')][:200]
    # A5 milestone 3: the renderer this process selected and what drew its frames.
    record['mode']=mode
    gpu_lines=[l for l in stderr.splitlines() if l.startswith(('ANDRODOS_GPU_SELECT=','ANDRODOS_GPU_HWUI=','ANDRODOS_GPU_HWUI_EGL=','ANDRODOS_GPU_PRESENTER=','ANDRODOS_GPU_LOST','ANDRODOS_GPU_HWUI_READBACK_ERROR','ANDRODOS_GPU_HWUI_EGL_ERROR','ANDRODOS_GPU_SWAP_ERROR','ANDRODOS_GPU_WINDOW_SURFACE_ERROR','ANDRODOS_FRAME_STATS','ANDRODOS_FRAME_STAGES','ANDRODOS_GPU_SHADERS=','ANDRODOS_GPU_SHADER_CACHE=','ANDRODOS_GPU_FRAMES=','ANDRODOS_GPU_FRAME_PATH'))]
    record['gpu']={'lines':gpu_lines[:30],'selection':tests.gpu_selections(stderr),'frame_stats':None}
    try:
        # A malformed frame report fails this run's GPU checks (named), as any check does.
        record['gpu']['frame_stats']=tests.frame_stats(stderr)
        if mode=='gpu':
            tests.require_forced_warp(stderr,name)
            # Owner decision, 15 December 2026: a window that asked for software
            # drawing itself (its ActivityInfo or its attributes) is listed, not counted.
            hwui=tests.require_hwui_frames(stderr,name,software_windows=True);record['gpu']['software_windows']=hwui['software_windows']
            tests.require('ANDRODOS_GPU_HWUI=installed' in stderr and 'ANDRODOS_GPU_BRIDGE=installed' in stderr,name+': HWUI or the presenter not installed')
            tests.require(not any(l.startswith(('ANDRODOS_GPU_HWUI_READBACK_ERROR','ANDRODOS_GPU_HWUI_EGL_ERROR','ANDRODOS_GPU_SWAP_ERROR','ANDRODOS_GPU_WINDOW_SURFACE_ERROR','ANDRODOS_GPU_HWUI_RESIZE_ERROR')) for l in stderr.splitlines()),name+': EGL error')
            # HWUI's RenderThread stays after the app closed (milestone 2).
            tests.require(proof and proof.get('renderer_threads')==1,name+': renderer threads not reported')
            # A6 shader cache (art/framework/GPU-HOST.md "Shader cache"): the app's
            # EGL blob cache is its own file in its cache directory; a later run on
            # the same data takes the programs an earlier run compiled from it.
            cache=tests.shader_cache_stats(stderr);record['gpu']['shader_cache']=cache
            tests.require(len(cache)==1 and cache[0]['file'].startswith('/data/user/0/%s/'%app['id']) and cache[0]['save_errors']==0,
                name+': no shader cache in the app\'s cache directory: %r'%cache)
            if number>1:tests.require(cache[0]['loaded']>0 and cache[0]['hits']>0,name+': the shader cache was not hit on a later run: %r'%cache)
        elif gpu_built:
            tests.require_cpu_fallback(stderr,name);tests.require_software_frames(stderr,name)
            tests.require(proof and proof.get('renderer_threads')==0,name+': renderer threads on the CPU path')
        record['gpu']['passed']=True
    except RuntimeError as error:
        record['gpu']['passed']=False;record['gpu']['error']=str(error)
    image_expected=(Path(runtime)/'boot/boot-image.sha256').is_file()
    # WebView (art/framework/WEBVIEW-HOST.md): WebView2 starts only when a
    # WebView is shown (or CookieManager is used). None of the pinned apps
    # shows one (Markor constructs one in Application.onCreate), so every run
    # keeps the one-process job.
    record['webview']=(proof or {}).get('webview')
    try:
        tests.require_one_process_job(proof,name);record['webview_ok']=True
    except RuntimeError as error:
        record['webview_ok']=False;record['webview_error']=str(error)
    # Guest paths (art/framework/ACTIVITY-HOST.md): the paths the app sees
    # for itself and every log line are free of the user's profile and the
    # host data root; its environment is an Android app process's.
    try:
        record['app_paths']=tests.require_guest_paths(stderr,name,tests.host_private_strings(root),app['id'])
        # The environment, working directory and identity the app sees
        # (ANDRODOS_APP_ENV): an Android 16 app process's, no host value.
        record['app_environment']=tests.require_guest_environment_line(stderr,name,app['id']);record['guest_paths_ok']=True
    except RuntimeError as error:
        record['guest_paths_ok']=False;record['guest_paths_error']=str(error)
    record['passed']=bool(record['guest_paths_ok'] and record['webview_ok'] and record['host_calls_ok'] and record['gpu']['passed'] and not record.get('error') and proc.returncode==0 and proof and proof.get('passed') is True and proof.get('app_ran_and_closed') is True
        and 'ANDRODOS_CLOSE_EXCEPTION=' not in stderr  # the user is not told of a fault while the app closes; this test is
        and (not image_expected or (proof.get('boot_image') is True and record['boot_image_used'] and record['jit']['passed']))
        and proof.get('appcontainer')==1 and proof.get('host_read')==-5 and record.get('colors',0)>2
        and proof.get('data_existing') is (number>1) and proof.get('profile_created') is (number==1 or bool(spec.get('restart'))))
    print(json.dumps({'run':{k:record.get(k) for k in ['run','mode','restart','passed','exit','window_seconds','start_times','resources','disk_kb','boot_image_used','webview_ok','guest_paths_ok','guest_paths_error']},'gpu':record['gpu'],'crash':record['crash'],
        'jit':{k:record['jit'].get(k) for k in ['passed','status','art','app_method_sample']}},ensure_ascii=False),flush=True)
    return record

def disk_use(base,apk_bytes):
    """What the app takes on the disk after its runs, in bytes, by kind. Here the
    APK comes from outside the library and is copied into the app's folder; an
    app the manager installed has one APK on the disk (a hard link, checked by
    the apps gate: ANDRODOS_APP_APKS_SHARED), before beta 13 it had two."""
    kinds={'apks':0,'libraries':0,'compiled':0,'web_view':0,'caches':0,'data':0};seen=set()
    for f in Path(base).rglob('*'):
        try:
            if f.is_symlink() or not f.is_file():continue
            info=f.stat();key=(info.st_dev,info.st_ino)
        except OSError:continue
        if key in seen or 'jit-code' in f.name:continue  # one file under two names; the test's own dump
        seen.add(key);parts=f.relative_to(base).parts;suffix=f.suffix.lower()
        kind=('apks' if suffix=='.apk' else 'libraries' if suffix=='.so' or 'lib' in parts[:-1] else 'compiled' if suffix in ('.oat','.odex','.vdex','.art','.prof')
              else 'web_view' if 'app_webview' in parts else 'caches' if 'cache' in parts or 'code_cache' in parts else 'data')
        kinds[kind]+=info.st_size
    other=sum(v for k,v in kinds.items() if k!='apks')
    return {**kinds,'one_apk_total':other+apk_bytes,'two_apks_total':other+2*apk_bytes}
def run(app,engine,runtime,framework,out,ui,mode='cpu',gpu_built=False,total_runs=0,label=''):
    """The app's runs over one persistent profile and data directory, then the
    files it must have stored, read from outside the engine. total_runs (A5
    stability): an app with several runs repeats its last run until it has
    that many, and every run is made even after a failed one."""
    apk=out/app['file'];source=fetch(app,apk) if not apk.is_file() else 'checked copy'
    require(apk.stat().st_size==app['bytes'] and sha(apk)==app['sha256'],'Pinned APK mismatch')
    root=Path(tempfile.gettempdir())/'AndroDos apps שלום';tests.remove_data(root)
    profile='AndroDos.App.'+app['id'];tests.delete_app_profile(profile)
    record={'id':app['id'],'mode':mode,'version_code':app['version_code'],'apk_sha256':app['sha256'],'source':source,'runs':[]}
    if label:record['label']=label
    specs=app.get('runs',[{'scenario':app.get('scenario',[])}]);repeat=len(specs)>1 and total_runs>len(specs)
    try:
        for number,spec in enumerate(specs,1):
            record['runs'].append(run_once(app,number,spec,engine,runtime,apk,framework,root,out,ui,mode,gpu_built,label))
            if not record['runs'][-1]['passed'] and not repeat:break
        # A5 stability: the app's last run (it reopens the data) again.
        for number in range(len(specs)+1,total_runs+1) if repeat else []:
            record['runs'].append(run_once(app,number,specs[-1],engine,runtime,apk,framework,root,out,ui,mode,gpu_built,label))
        record['disk']=disk_use(root/app['id'],app['bytes'])
        # What the app stored in its own storage (ANDROID_DATA/media/0).
        media=root/app['id']/'first/media/0'
        record['storage_files']=sorted([{'file':f.relative_to(media).as_posix(),'bytes':f.stat().st_size} for f in media.rglob('*') if f.is_file()],key=lambda r:r['file']) if media.is_dir() else None
        checked={}
        for relative,text in app.get('expect_files',{}).items():
            f=media/relative;checked[relative]=f.read_text(encoding='utf-8') if f.is_file() else None
        record['files']=checked
        record['files_ok']=all(checked[k]==v for k,v in app.get('expect_files',{}).items())
        # Files in the app's private data (ANDROID_DATA, /data in the app):
        # binary formats are checked by their leading bytes and size.
        data=root/app['id']/'first';private={}
        for relative,rule in app.get('expect_data_files',{}).items():
            f=data/relative
            if f.is_file():
                head=f.read_bytes()[:len(bytes.fromhex(rule.get('prefix_hex','')))]
                private[relative]={'bytes':f.stat().st_size,'prefix_hex':head.hex(),'sha256':sha(f)}
            else:private[relative]=None
        record['data_files']=private
        record['files_ok']=record['files_ok'] and all(private[k] and private[k]['bytes']>=rule.get('min_bytes',1) and private[k]['prefix_hex']==rule.get('prefix_hex','')
            for k,rule in app.get('expect_data_files',{}).items())
    finally:
        tests.delete_app_profile(profile);shutil.rmtree(root,ignore_errors=True)
    # Native libraries the app must have loaded (A4): every one named in
    # native_expect loaded with no stubbed import, and no run reached an
    # unimplemented function or a FORTIFY stop.
    lines=[l for r in record['runs'] for l in r.get('lines',[])]
    record['native_loaded']=[l for l in lines if l.startswith('ANDRODOS_APP_NATIVE loaded ')]
    record['math_libm']=[l for l in lines if l.startswith('ANDRODOS_APP_MATH_LIBM loaded ')]
    record['native_failures']=[l for l in lines if l.startswith(('ANDRODOS_APP_NATIVE unimplemented function called','ANDRODOS_APP_NATIVE FORTIFY','ANDRODOS_APP_NATIVE abort','ANDRODOS_APP_NATIVE stack corruption'))]
    record['native_ok']=not record['native_failures'] and all(any(l.startswith('ANDRODOS_APP_NATIVE loaded %s '%name) and ' stubbed=0' in l for l in record['native_loaded'])
        for name in app.get('native_expect',[])) and \
        all(' libc=subset ' in l and ' fs_other=0 ' in l and l.endswith(' stubbed=0') for l in record['math_libm'])
    # A4 (NDK-HOST.md, "Default C library"): an app with native code runs over the original
    # libc.so by default, the subset only when asked (the experiment's fallback runs).
    if app.get('native_expect'):
        selections=[l for r in record['runs'] for l in r.get('bionic_lines',[]) if l.startswith('ANDRODOS_BIONIC_LIBC=')]
        want='ANDRODOS_BIONIC_LIBC=subset reason=requested' if mode=='subset-libc' else 'ANDRODOS_BIONIC_LIBC=original reason=default'
        record['libc_selection']=sorted(set(selections))
        record['native_ok']=record['native_ok'] and record['libc_selection']==[want] and len(selections)==len(record['runs']) and \
            all((' libc=original ' in l)==(mode!='subset-libc') for l in record['native_loaded'])
    # A6 M-c: with the boot image, ART's JIT compiled the app's own methods (their
    # entry point is JIT code) in every run; how many per run.
    record['jit_app_methods']=[(r.get('jit') or {}).get('app_methods',0) for r in record['runs']]
    record['jit_ok']=not (Path(runtime)/'boot/boot-image.sha256').is_file() or all(n>0 for n in record['jit_app_methods'])
    record['passed']=bool(record['runs'] and all(r['passed'] for r in record['runs']) and record.get('files_ok') and record['native_ok'] and record['jit_ok'])
    record['required']=app.get('required',True)
    return record

def stage_angle(angle,runtime):
    """ANGLE checked against its build report and the pinned lock (as the
    framework qualification checks it), staged beside the resource provider."""
    report=json.loads((angle/'report.json').read_text());lock=ROOT/'art/framework/angle-inputs.lock.json'
    require(report['built'] and report['lock_sha256']==sha(lock) and report['angle']==json.loads(lock.read_text())['angle'],'ANGLE must be built from the pinned lock')
    outputs={row['file']:row['sha256'] for row in report['outputs']}
    for name in ['libEGL.dll','libGLESv2.dll']:
        require(sha(angle/name)==outputs[name],'Changed ANGLE output: '+name);shutil.copyfile(angle/name,runtime/name)
    return {'commit':report['angle']['commit'],'libEGL.dll':outputs['libEGL.dll'],'libGLESv2.dll':outputs['libGLESv2.dll']}

def compare_passes(apps):
    """Per app: the default (CPU drawing) pass against the WARP pass, run by
    run: the app process's CPU time (its job's user+kernel time), the run's
    length, the time to the window and the frame render times."""
    rows=[]
    by={(r['id'],r['mode']):r for r in apps}
    for (app_id,mode),cpu in by.items():
        if mode!='cpu' or (app_id,'gpu') not in by:continue
        gpu=by[(app_id,'gpu')]
        for c,g in zip(cpu['runs'],gpu['runs']):
            def side(r,key):
                stats=(r.get('gpu') or {}).get('frame_stats') or {}
                return {'cpu_ms':(r.get('resources') or {}).get('cpu_ms'),'wall_ms':(r.get('resources') or {}).get('wall_ms'),
                    'window_seconds':r.get('window_seconds'),'peak_working_set_mb':(r.get('resources') or {}).get('peak_working_set_mb'),
                    'frames':stats.get(key),'frame_ms':stats.get(key+'_ms'),'stages':stats.get('stages')}
            rows.append({'app':app_id,'run':c['run'],'cpu_drawing':side(c,'software'),'warp':side(g,'hwui'),'both_passed':c['passed'] and g['passed']})
    def total(rows,side,key):
        values=[r[side][key] for r in rows if isinstance(r[side].get(key),(int,float))]
        return sum(values) if values else None
    return {'runs':rows,'cpu_ms_total':{'cpu_drawing':total(rows,'cpu_drawing','cpu_ms'),'warp':total(rows,'warp','cpu_ms')},
            'frames_total':{'cpu_drawing':total(rows,'cpu_drawing','frames'),'warp':total(rows,'warp','frames')}}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['engine','native-build','framework','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--resource-fixture',required=True,help='The signed resource APK build (system fonts)')
    p.add_argument('--bionic',required=True,help='bionic-libm-build.py output (original libm.so, compared with Google\'s; bionic-libz-build.py\'s libz.so in its libz/)')
    p.add_argument('--lock',default=str(ROOT/'art/framework/app-probes.lock.json'))
    p.add_argument('--angle',help='angle-windows-build.py output: adds the GPU pass (ANDRODOS_GPU=warp) and makes the default pass prove the CPU fallback')
    p.add_argument('--webview-provider',help='webview-provider-build.py output: the WebView provider staged in /system (with --webview-bridge)')
    p.add_argument('--webview-bridge',help='webview-bridge-windows-build.py output (AndroDosWebView2.dll)')
    p.add_argument('--gpu-stress',type=int,default=0,help='A5 stability: the GPU pass of each stress app reaches this many engine runs (see above); every run must pass and none may fault')
    p.add_argument('--gpu-stress-apps',nargs='*',help='The apps --gpu-stress applies to (default: every app)')
    p.add_argument('--symbols',nargs='*',default=[],help='native-symbols.json files that name the frames of a native fault (scripts/crash-symbolize.py)')
    p.add_argument('--bionic-libc-experiment',action='store_true',help='A4: also run every app once over the fallback, the hand-written bionic subset (ANDRODOS_BIONIC_LIBC=subset; the original libc.so is the default); reported, never a gate')
    a=p.parse_args();require(platform.system()=='Windows' and platform.machine().lower() in ['amd64','x86_64'],'Actual Windows x64 required')
    require(bool(a.webview_provider)==bool(a.webview_bridge),'The WebView provider and its library go together')
    engine=Path(a.engine).resolve();native=Path(a.native_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    global SYMBOLIZER;SYMBOLIZER=tests.crash_symbols(a.symbols)
    require(not a.gpu_stress or a.angle,'--gpu-stress needs the GPU pass (--angle)')
    manifest=json.loads((Path(a.framework)/'report.json').read_text());framework=Path(a.framework).resolve()/manifest['output']['file']
    require(sha(framework)==manifest['output']['sha256'],'Changed Framework candidate')
    require((native/'runtime/AndroDosFrameworkResources.dll').exists(),'run-app needs the resource provider (resource_probe)')
    # The runtime's read-only /system: the same checked system fonts the
    # framework qualification stages (from the signed resource APK, each font
    # verified against font-data.lock.json), removed again afterwards.
    fixture=Path(a.resource_fixture).resolve();fixture_report=json.loads((fixture/'report.json').read_text())
    font_apk=fixture/'resource-fixture.apk';lock_file=ROOT/'art/framework/font-data.lock.json';lock=json.loads(lock_file.read_text())
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256']==sha(font_apk),'Changed signed resource APK')
    import zipfile
    with zipfile.ZipFile(font_apk) as archive:
        for row in lock['files']:
            data=archive.read('assets/'+row['asset']);require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed signed font asset')
    system=native/'runtime/system'
    result={'passed':False,'windows':platform.platform(),'apps':[]}
    def save():(out/'report.json').write_text(json.dumps(result,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    ui=tests.ProductRunUser()
    try:
        result['system_font_files']=tests.stage_system_fonts(system,font_apk)
        require(a.bionic,'Real apps need the original libm.so and libz.so (--bionic)')
        result['system_bionic']=tests.stage_system_bionic(system,Path(a.bionic).resolve())
        # A device with WebView: the provider is preinstalled for every app.
        if a.webview_provider:result['webview_provider']=tests.stage_webview_provider(system,Path(a.webview_provider).resolve(),Path(a.webview_bridge).resolve(),Path(a.framework).resolve())
        if a.angle:result['angle']=stage_angle(Path(a.angle).resolve(),native/'runtime')
        else:require(not (native/'runtime/libEGL.dll').exists() and not (native/'runtime/libGLESv2.dll').exists(),'Unverified ANGLE in runtime bundle')
        stress_apps=set(a.gpu_stress_apps) if a.gpu_stress_apps else None;extra_passes=[]
        for app in json.loads(Path(a.lock).read_text())['apps']:
            stressed=a.gpu_stress>0 and (stress_apps is None or app['id'] in stress_apps)
            for mode in (['cpu','gpu'] if a.angle else ['cpu']):
                total=a.gpu_stress if stressed and mode=='gpu' else 0
                record=run(app,engine,native/'runtime',framework,out,ui,mode,bool(a.angle),total);result['apps'].append(record);save()
                print(json.dumps({'app':record},ensure_ascii=False),flush=True)
            # A5 stability: an app with one run repeats its whole GPU pass.
            if stressed and len(app.get('runs',[None]))==1:
                for number in range(2,a.gpu_stress+1):
                    record=run(app,engine,native/'runtime',framework,out,ui,'gpu',True,0,'stress%02d'%number);extra_passes.append(record);save()
                    print(json.dumps({'stress_pass':{k:record.get(k) for k in ('id','label','passed')}},ensure_ascii=False),flush=True)
        if a.angle:result['warp_vs_cpu']=compare_passes(result['apps']);save()
        if a.gpu_stress>0:
            # Every GPU run of each stress app: how many, how many passed, and
            # every native fault (none allowed, required apps or not).
            result['gpu_stress']={'runs_per_app':a.gpu_stress,'apps':{}}
            for app in json.loads(Path(a.lock).read_text())['apps']:
                if stress_apps is not None and app['id'] not in stress_apps:continue
                passes=[r for r in result['apps']+extra_passes if r['id']==app['id'] and r['mode']=='gpu']
                runs=[(r.get('label',''),x) for r in passes for x in r['runs']]
                result['gpu_stress']['apps'][app['id']]={'runs':len(runs),'passed':sum(1 for _,x in runs if x['passed']),'passes':len(passes),
                    'passes_passed':sum(1 for r in passes if r['passed']),'required':app.get('required',True),
                    'faults':[{'pass':label,'run':x['run'],'crash':x['crash']} for label,x in runs if x.get('crash')]}
            result['gpu_stress_extra_passes']=extra_passes;save()
        if a.bionic_libc_experiment:
            result['subset_libc_experiment']=[]
            for app in json.loads(Path(a.lock).read_text())['apps']:
                try:
                    record=run(app,engine,native/'runtime',framework,out,ui,'subset-libc',bool(a.angle))
                except Exception as error:
                    record={'id':app['id'],'mode':'subset-libc','passed':False,'error':str(error)[-2000:]}
                record['required']=False;record['experiment']='the fallback bionic subset (ANDRODOS_BIONIC_LIBC=subset); not a gate'
                result['subset_libc_experiment'].append(record);save()
                print(json.dumps({'subset_libc_experiment':{k:record.get(k) for k in ('id','passed','native_ok','native_failures','error')}},ensure_ascii=False),flush=True)
        # An app still being brought up (required: false) is run and reported
        # but does not decide the gate; every required app must pass, in each pass.
        result['passed']=all(r['passed'] for r in result['apps'] if r['required'])
        if a.gpu_stress>0:
            # Each stress app reached its runs and no run faulted; a required
            # app's extra passes must pass like its first.
            stress=result['gpu_stress']['apps']
            result['gpu_stress']['passed']=all(s['runs']>=a.gpu_stress and not s['faults'] for s in stress.values()) and \
                all(r['passed'] for r in extra_passes if r.get('required',True))
            result['passed']=result['passed'] and result['gpu_stress']['passed']
    finally:
        shutil.rmtree(system,ignore_errors=True)
        for name in ['libEGL.dll','libGLESv2.dll']:(native/'runtime'/name).unlink(missing_ok=True)
        save()
    require(result['passed'],'Real app run failed: '+', '.join('%s (%s)'%(r['id'],r['mode']) for r in result['apps'] if r['required'] and not r['passed'])+
        ('' if result.get('gpu_stress',{}).get('passed',True) else '; GPU stress: '+json.dumps({k:{'runs':v['runs'],'passed':v['passed'],'faults':len(v['faults'])} for k,v in result['gpu_stress']['apps'].items()})))

if __name__=='__main__':main()
