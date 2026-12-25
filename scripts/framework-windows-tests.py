"""Require real Framework/APK Activity construction inside Windows AppContainer.

A passing component probe still does not establish lifecycle, rendering or UI.
"""
import os,re,shutil,argparse,base64,ctypes,hashlib,importlib.util,json,platform,struct,subprocess,tempfile,threading,time,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
_spec=importlib.util.spec_from_file_location('canvas_audit',ROOT/'scripts/framework-canvas-jni-audit.py');canvas_audit=importlib.util.module_from_spec(_spec);_spec.loader.exec_module(canvas_audit)

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def font_assets(lock):
    """The font assets of the font data (scripts/framework-font-data.py)."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('framework_font_data',Path(__file__).resolve().parents[1]/'scripts/framework-font-data.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);return module.font_assets(lock)
def require(v,m):
    if not v:raise RuntimeError(m)
# A5 milestone 2: full window frames (ANDRODOS_WINDOW_FRAME_FULL=WxH:source:
# base64 of zlib 32-bit BGRA rows, top-down) printed by the compositor in the
# window gate, and their comparison.
def full_frames(stderr):
    import zlib
    frames=[]
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_WINDOW_FRAME_FULL='):continue
        size,source,data=line.split('=',1)[1].split(':',2);width,height=map(int,size.split('x'))
        pixels=zlib.decompress(base64.b64decode(data,validate=True));require(len(pixels)==width*height*4,'Truncated full frame')
        frames.append({'width':width,'height':height,'source':source,'pixels':pixels})
    return frames
def write_png(path,width,height,bgra):
    import struct,zlib
    rows=bytearray()
    for y in range(height):
        rows.append(0);row=bgra[y*width*4:(y+1)*width*4]
        for x in range(0,len(row),4):rows+=bytes((row[x+2],row[x+1],row[x],row[x+3]))
    chunk=lambda kind,body:struct.pack('>I',len(body))+kind+body+struct.pack('>I',zlib.crc32(kind+body)&0xffffffff)
    path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(bytes(rows),6))+chunk(b'IEND',b''))
# Compares the GPU run's frame with the CPU run's (RGB, 8 bits per channel).
# An edge pixel of the CPU frame is one whose colour differs from a 4-neighbour.
# Differences are only allowed within `margin` pixels of an edge: anti-aliased
# edges (GPU coverage and the CPU scan converter differ there by design) and
# elevation shadows, which Android's hardware renderer draws next to raised
# views and its software Canvas does not.
def compare_frames(cpu,gpu,width,height,margin=12,regions=()):
    import array
    a=array.array('I');a.frombytes(cpu['pixels']);b=array.array('I');b.frombytes(gpu['pixels'])
    n=width*height;exact=within2=within8=0;diffs=[];largest=0
    for i in range(n):
        x=a[i]&0xFFFFFF;y=b[i]&0xFFFFFF
        if x==y:exact+=1;within2+=1;within8+=1;continue
        d=max(abs((x&255)-(y&255)),abs(((x>>8)&255)-((y>>8)&255)),abs((x>>16)-(y>>16)))
        if d<=2:within2+=1
        if d<=8:within8+=1
        largest=max(largest,d);diffs.append(i)
    # Summed-area table of the CPU frame's edge pixels.
    table=[0]*((width+1)*(height+1))
    for y in range(height):
        run=0;base=y*width
        for x in range(width):
            c=a[base+x]&0xFFFFFF
            edge=(x>0 and a[base+x-1]&0xFFFFFF!=c) or (x+1<width and a[base+x+1]&0xFFFFFF!=c) or (y>0 and a[base-width+x]&0xFFFFFF!=c) or (y+1<height and a[base+width+x]&0xFFFFFF!=c)
            run+=1 if edge else 0
            table[(y+1)*(width+1)+x+1]=table[y*(width+1)+x+1]+run
    def edges(x0,y0,x1,y1):
        x0=max(0,x0);y0=max(0,y0);x1=min(width,x1);y1=min(height,y1)
        return table[y1*(width+1)+x1]-table[y0*(width+1)+x1]-table[y1*(width+1)+x0]+table[y0*(width+1)+x0]
    far=[i for i in diffs if edges(i%width-margin,i//width-margin,i%width+margin+1,i//width+margin+1)==0]
    stats={'pixels':n,'exact':exact,'within_2':within2,'within_8':within8,'differing':len(diffs),'largest_difference':largest,
            'edge_pixels_cpu':edges(0,0,width,height),'margin':margin,'differing_away_from_edges':len(far),
            'first_far':[(i%width,i//width) for i in far[:8]]}
    # Per region the view tree reported (ANDRODOS_GPU_HWUI_REGION, window
    # coordinates) and outside all of them: pixels, identical, within 8.
    def inside(i,r):return r['left']<=i%width<r['right'] and r['top']<=i//width<r['bottom']
    per=[]
    for r in regions:
        x0,y0,x1,y1=max(0,r['left']),max(0,r['top']),min(width,r['right']),min(height,r['bottom'])
        count=max(0,x1-x0)*max(0,y1-y0);d=[i for i in diffs if inside(i,r)]
        over8=sum(1 for i in d if max(abs(((a[i]>>s)&255)-((b[i]>>s)&255)) for s in (0,8,16))>8)
        per.append(dict(r,pixels=count,differing=len(d),over_8=over8))
    def over(i):return max(abs(((a[i]>>s)&255)-((b[i]>>s)&255)) for s in (0,8,16))
    outside=[i for i in diffs if not any(inside(i,r) for r in regions)]
    covered=sum(1 for i in range(n) if any(inside(i,r) for r in regions)) if regions else 0
    stats['regions']=per
    stats['outside_regions']={'pixels':n-covered,'differing':len(outside),'over_8':sum(1 for i in outside if over(i)>8),
        'exact':n-covered-len(outside),'within_8':n-covered-sum(1 for i in outside if over(i)>8)}
    stats['over_8_outside_regions']=stats['outside_regions']['over_8']
    return stats
# A5 milestone 3 (art/framework/GPU-HOST.md "Automatic selection"): every app
# process with the resource JNI prints one ANDRODOS_GPU_SELECT line, and every
# activity host one ANDRODOS_FRAME_STATS line when its windows are gone.
def gpu_selections(stderr):
    import re
    found=[]
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_GPU_SELECT='):continue
        m=re.fullmatch(r'ANDRODOS_GPU_SELECT=(hardware|warp|cpu|none) reason=(\S+)( test=(\S+))?( skipped=\[(.*)\])? adapter=(.*)',line)
        require(m,'Malformed selection line: '+line)
        found.append({'select':m.group(1),'reason':m.group(2),'test':m.group(4),'skipped':m.group(6),'adapter':m.group(7),'line':line})
    return found
def report_fields(line):
    """The key=value fields of an engine report line. A line another thread's
    output was written into (the engine's stderr is shared with Java's) is
    malformed: a RuntimeError names it, never a parser exception."""
    fields=line.split()[1:]
    require(all('=' in f for f in fields),'Malformed report line (output interleaved?): '+line[:300])
    return {k:v for k,v in (f.split('=',1) for f in fields)}
def frame_stats_all(stderr):
    found=[]
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_FRAME_STATS '):continue
        record=report_fields(line)
        for key in ('software','hwui'):record[key]=int(record[key])
        for key in ('software_ms','hwui_ms'):
            record[key]=None if record[key]=='none' else {k:float(v) for k,v in (p.split('=',1) for p in record[key].split(','))}
        found.append(record)
    return found
def frame_stats(stderr):
    found=frame_stats_all(stderr)
    if not found:return None
    # A6: the same process's frame stages (one ANDRODOS_FRAME_STAGES line
    # after each ANDRODOS_FRAME_STATS line).
    stages=frame_stages_all(stderr)
    if len(stages)==len(found):found[-1]['stages']=stages[-1]
    return found[-1]
# A6 frame stages (art/framework/GPU-HOST.md "Frame stages"): the same stages
# for software and HWUI frames, each "none" or avg/p50/p95/max/n in ms.
FRAME_STAGES=['ui','sync','draw','flush','swap','readback','post','compose','present_wait','present','present_readback','display','total','to_screen']
def frame_stages_all(stderr):
    found=[]
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_FRAME_STAGES '):continue
        record=report_fields(line)
        stages={}
        for key in FRAME_STAGES:
            value=record.pop(key,None)
            require(value is not None,'Frame stage %s missing: %s'%(key,line))
            stages[key]=None if value=='none' else {k:float(v) for k,v in (p.split('=',1) for p in value.split(','))}
        found.append({'renderer':record.get('renderer'),'presenter':record.get('presenter'),'stages':stages})
    return found
def require_frame_stages(stderr,what,renderer,processes=1):
    """A6: every process printed its frame stages, measured the same way for
    both renderers: the UI thread, the post and the present of its frames and
    their total; HWUI frames also the RenderThread's sync, draw, flush and
    swap, and the presenter's queue; software frames none of those."""
    found=frame_stages_all(stderr)
    require(len(found)==processes,'%s: %d frame stage lines for %d processes'%(what,len(found),processes))
    measured=lambda s,k:s[k] is not None and s[k]['n']>0
    for f in found:
        s=f['stages']
        require(f['renderer']==renderer,'%s: frame stages of renderer %r, expected %r'%(what,f['renderer'],renderer))
        require(all(measured(s,k) for k in ('ui','post','present','total')),'%s: frame stages not measured: %r'%(what,s))
        if renderer=='hwui':
            require(all(measured(s,k) for k in ('sync','draw','flush','swap','compose','present_wait')),'%s: HWUI frame stages not measured: %r'%(what,s))
        else:
            require(all(s[k] is None for k in ('sync','draw','flush','swap','readback','compose','present_wait','present_readback')),
                '%s: RenderThread or presenter stages for software frames: %r'%(what,s))
    return found
def host_private_strings(*roots):
    """Every spelling of the Windows user's profile, its name and the given
    host directories (the data root) a log line or a Java path could hold:
    long and 8.3 forms, with and without the drive, with either separator."""
    import ctypes
    values=set()
    for name in ('USERNAME',):
        v=os.environ.get(name)
        if v and len(v)>=3:values.add(v)
    paths=[os.environ.get('USERPROFILE')]+[str(r) for r in roots]
    for path in [p for p in paths if p]:
        buffer=ctypes.create_unicode_buffer(32768);n=ctypes.windll.kernel32.GetShortPathNameW(path,buffer,32768)
        for form in {path,buffer.value if 0<n<32768 else path}:
            for spelling in (form,form.replace('\\','/')):
                values.add(spelling)
                if len(spelling)>2 and spelling[1]==':':values.add(spelling[2:])
    return sorted(values,key=len,reverse=True)
def require_guest_paths(stderr,what,private,app_id):
    """Guest paths (art/framework/ACTIVITY-HOST.md): no stderr line names the
    user or the host data root, and the paths the app sees for itself
    (ANDRODOS_APP_PATHS: ApplicationInfo and its context's directories,
    absolute and canonical) are the guest paths /data/app/<id>/base.apk and
    /data/user/0/<id>/..."""
    low=[s.lower() for s in private]
    leaked=[l for l in stderr.splitlines() if any(s in l.lower() for s in low)]
    require(not leaked,'%s: host paths or the user name in the log: %r'%(what,leaked[:5]))
    lines=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_APP_PATHS ')]
    require(len(lines)==1,'%s: expected one ANDRODOS_APP_PATHS line, got %r'%(what,lines))
    paths=dict(p.split('=',1) for p in lines[0].split(' ')[1:])
    expected={'sourceDir':'/data/app/%s/base.apk'%app_id,'publicSourceDir':'/data/app/%s/base.apk'%app_id,'dataDir':'/data/user/0/'+app_id,
        'nativeLibraryDir':'/data/user/0/%s/lib'%app_id,'filesDir':'/data/user/0/%s/files'%app_id,'cacheDir':'/data/user/0/%s/cache'%app_id,
        'codeCacheDir':'/data/user/0/%s/code_cache'%app_id,'contextDataDir':'/data/user/0/'+app_id}
    for key in ('filesDir','cacheDir','codeCacheDir','contextDataDir'):expected[key+'Canonical']=expected[key]
    require(paths==expected,'%s: the app sees other paths than its guest paths: %r'%(what,{k:paths.get(k) for k in expected if paths.get(k)!=expected[k]}))
    return paths
# The environment of an Android 16 app process, as the app must see it from Java
# (System.getenv) and from native code (environ, getenv): system/core's
# rootdir/init.environ.rc.in at android-16.0.0_r1 (68be0c2), init's PATH
# (_PATH_DEFPATH, bionic libc/include/paths.h at 09a271a), init.rc's
# DOWNLOAD_CACHE, and the class paths derive_classpath exports, naming the boot
# jars this engine runs where a device has them. No Windows variable.
GUEST_BOOTCLASSPATH=':'.join(['/apex/com.android.art/javalib/core-oj.jar','/apex/com.android.art/javalib/core-libart.jar',
    '/apex/com.android.art/javalib/okhttp.jar','/apex/com.android.art/javalib/bouncycastle.jar','/apex/com.android.art/javalib/apache-xml.jar',
    '/system/framework/framework.jar','/apex/com.android.i18n/javalib/core-icu4j.jar','/apex/com.android.conscrypt/javalib/conscrypt.jar'])
GUEST_ENVIRONMENT={
    'PATH':'/product/bin:/apex/com.android.runtime/bin:/apex/com.android.art/bin:/apex/com.android.virt/bin:/system_ext/bin:/system/bin:/system/xbin:/odm/bin:/vendor/bin:/vendor/xbin',
    'ANDROID_BOOTLOGO':'1','ANDROID_ROOT':'/system','ANDROID_ASSETS':'/system/app','ANDROID_DATA':'/data','ANDROID_STORAGE':'/storage',
    'ANDROID_ART_ROOT':'/apex/com.android.art','ANDROID_I18N_ROOT':'/apex/com.android.i18n','ANDROID_TZDATA_ROOT':'/apex/com.android.tzdata',
    'EXTERNAL_STORAGE':'/sdcard','ASEC_MOUNTPOINT':'/mnt/asec','DOWNLOAD_CACHE':'/data/cache',
    'BOOTCLASSPATH':GUEST_BOOTCLASSPATH,'DEX2OATBOOTCLASSPATH':GUEST_BOOTCLASSPATH}
def guest_app_environment(app_id):
    """An app process's environment once the original ActivityThread bound the
    app: init's, plus TMPDIR, which handleBindApplication sets to the app's
    cache directory (Os.setenv), as on a device."""
    return dict(GUEST_ENVIRONMENT,TMPDIR='/data/user/0/%s/cache'%app_id)
# A drive-qualified path (C:\..., d:/...) in any value; "http://" does not match.
HOST_DRIVE=re.compile(r'(?<![A-Za-z])[A-Za-z]:[\\/]')
def host_identity_strings(*roots):
    """What must never reach an app (lower case): every spelling of the user's
    profile and the given host directories (host_private_strings), the
    account, domain and computer names, and any \\Users\\ directory."""
    values={s.lower() for s in host_private_strings(*roots)}
    for name in ('USERNAME','COMPUTERNAME','USERDOMAIN'):
        v=os.environ.get(name)
        if v and len(v)>=3:values.add(v.lower())
    values.update(['\\users\\','/users/'])
    return sorted(values,key=len,reverse=True)
def host_leaks(value,identity):
    low=value.lower();found=[s for s in identity if s in low]
    if HOST_DRIVE.search(value):found.append('drive path')
    return found
def require_host_environment(text,what,identity,app_id):
    """The fixture's hostenv.txt (HostEnvProbe.java, jni/fixtureenv.c): no value
    names the Windows user, the computer, a drive or a host directory, and the
    app sees an Android 16 app process's environment, working directory,
    identity and file system from Java and from native code: 8.3 short names
    and ".." never leave the guest file system, canonical paths and
    readlink(/proc/self/fd) are guest paths."""
    import urllib.parse
    require(text,'%s: hostenv.txt was not written'%what)
    rows={}
    for line in text.splitlines():
        if '\t' in line:
            key,value=line.split('\t',1);rows[key]=urllib.parse.unquote(value,errors='replace')
    problems=[]
    def want(key,expected):
        if rows.get(key)!=expected:problems.append('%s=%r, expected %r'%(key,rows.get(key),expected))
    want('end','done')
    leaked={k:v for k,v in rows.items() if host_leaks(v,identity)}
    if leaked:problems.append('host values reach the app: %r'%{k:leaked[k] for k in sorted(leaked)[:40]})
    environment=guest_app_environment(app_id)
    for side in ('java.environ.','native.environ.'):
        seen={k[len(side):]:v for k,v in rows.items() if k.startswith(side)}
        if seen!=environment:problems.append('%s differs from an Android app process: extra %r missing %r changed %r'%(side,
            sorted(set(seen)-set(environment)),sorted(set(environment)-set(seen)),{k:seen[k] for k in seen if k in environment and seen[k]!=environment[k]}))
    for key in [k for k in rows if k.startswith(('java.getenv.','java.osgetenv.','native.getenv.'))]:
        want(key,environment.get(key.split('.',2)[2],'null'))
    for key,expected in {'java.property.user.dir':'/','java.property.user.home':'','java.property.user.name':'u0_a0',
            'java.property.java.home':'/apex/com.android.art','java.property.os.name':'Linux','java.uname.sysname':'Linux',
            'java.uname.nodename':'localhost','native.uname.sysname':'Linux','native.uname.nodename':'localhost','native.gethostname':'localhost',
            'java.getpwuid.name':'u0_a0','java.getpwuid.dir':'/data','native.getcwd':'/',
            'java.environment.data.path':'/data','java.environment.root.path':'/system','java.environment.storage.path':'/storage',
            'java.environment.downloadCache.path':'/data/cache','java.context.files.canonical':'/data/user/0/%s/files'%app_id,
            'native.realpath.files':'/data/user/0/%s/files'%app_id,'native.readlink.fd':'/data/user/0/%s/files/hostenv-fd.txt'%app_id,
            'native.realpath.fdfile':'/data/user/0/%s/files/hostenv-fd.txt'%app_id,'native.realpath:.':'/','native.realpath:/':'/',
            'native.realpath:..':'/','native.realpath:../../..':'/','native.readlink:/proc/self/cwd':'/'}.items():
        want(key,expected)
    tmpdir=rows.get('java.property.java.io.tmpdir')
    if tmpdir not in ('/tmp','/data/user/0/%s/cache'%app_id):problems.append('java.io.tmpdir=%r is not an app process\'s'%tmpdir)
    # The guest working directory is "/": "." and every parent of it is "/".
    for probe in ('.','..','../../..','../../../..','','/','/data/..','/data/../..'):
        want('java.probe:%s.canonical'%probe,'/')
    # Relative names resolve against user.dir, "/".
    # (keys are java.probe:<name>.absolute: "", "." and "..").
    want('java.probe:.absolute','/');want('java.probe:..absolute','/.');want('java.probe:...absolute','/..')
    # Names that would leave the guest file system: 8.3 short names of host
    # directories, the host's own directories, parents of the root. None of
    # them exists for the app, from Java or from native code.
    for probe in ('/PROGRA~1','/PROGRA~2','PROGRA~1','/Windows','/WINDOWS/system32','/Users','/ProgramData/Microsoft','/ProgramData',
                  '../../../../Windows','../../../../PROGRA~1','/data/../../PROGRA~1'):
        want('java.probe:%s.exists'%probe,'false');want('java.probe:%s.list'%probe,'null')
        want('native.access:%s'%probe,'errno=2')
        if not (rows.get('native.realpath:'+probe) or '').startswith('errno='):problems.append('native realpath(%s) resolved: %r'%(probe,rows.get('native.realpath:'+probe)))
    # A short name of a directory inside a mount stays inside it.
    short='/data/user/0/COMAND~1.RES'
    if rows.get('java.probe:%s.exists'%short)=='true':want('java.probe:%s.canonical'%short,'/data/user/0/'+app_id)
    if not (rows.get('native.realpath:'+short) or '').startswith('errno='):want('native.realpath:'+short,'/data/user/0/'+app_id)
    require(not problems,'%s: the app learns about its host or leaves the guest file system:\n  %s'%(what,'\n  '.join(problems)))
    return {k:rows[k] for k in sorted(rows) if not k.startswith(('java.property.','java.getenv.','java.osgetenv.','native.getenv.'))}
def require_guest_environment_line(stderr,what,app_id):
    """ANDRODOS_APP_ENV (HostActivityLauncher.reportPaths): the environment,
    working directory and identity every app sees in a product run (real
    apps too) are an Android 16 app process's, never the host's."""
    import urllib.parse
    lines=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_APP_ENV ')]
    require(len(lines)==1,'%s: expected one ANDRODOS_APP_ENV line, got %d'%(what,len(lines)))
    values={k:urllib.parse.unquote_plus(v) for k,v in (p.split('=',1) for p in lines[0].split(' ')[1:])}
    environment={k[4:]:v for k,v in values.items() if k.startswith('env.')};expected=guest_app_environment(app_id)
    require(environment==expected,'%s: the app\'s environment is not an Android app process\'s: extra %r missing %r changed %r'%(what,
        sorted(set(environment)-set(expected)),sorted(set(expected)-set(environment)),
        {k:environment[k] for k in environment if k in expected and environment[k]!=expected[k]}))
    other={k:v for k,v in values.items() if not k.startswith('env.')}
    expected={'user.dir':'/','user.home':'','user.name':'u0_a0','java.home':'/apex/com.android.art','os.name':'Linux','nodename':'localhost'}
    require({k:other.get(k) for k in expected}==expected and other.get('java.io.tmpdir') in ('/tmp','/data/user/0/%s/cache'%app_id),
        '%s: the app\'s properties are not an Android app process\'s: %r'%(what,other))
    return values
WARP_ADAPTER='Microsoft Basic Render Driver|vendor=0x1414|device=0x008c|'
WARP_SKIPPED='Microsoft Basic Render Driver|vendor=0x1414|device=0x008c:software'
def require_single_selection(stderr,what,processes=1):
    """One selection line per app process, all the same selection."""
    selections=gpu_selections(stderr)
    require(len(selections)==processes and len({(s['select'],s['reason'],s['adapter']) for s in selections})==1,
        '%s: expected %d identical ANDRODOS_GPU_SELECT lines, got %r'%(what,processes,[s['line'] for s in selections]))
    return selections[0]
def require_cpu_fallback(stderr,what,processes=1):
    """The default run (ANDRODOS_GPU unset: automatic selection) on a host
    without a GPU: the selection says CPU and why (no hardware adapter; the
    only adapters are software ones, WARP among them), and nothing of the GPU
    path ran: no self-check, presenter, HWUI or device loss. This replaces the
    milestone 1-2 rule "no GPU line at all" with a positive proof."""
    s=require_single_selection(stderr,what,processes)
    require(s['select']=='cpu' and s['reason']=='no-hardware-adapter' and s['adapter']=='none' and s['test'] is None,
        '%s: automatic selection did not fall back to the CPU for want of a hardware adapter: %s'%(what,s['line']))
    skipped=[x.strip() for x in (s['skipped'] or '').split(';') if x.strip()]
    require(WARP_SKIPPED in skipped and all(x.endswith((':software',':remote',':deny-list-microsoft-software-or-virtual')) for x in skipped),
        '%s: an adapter was skipped for another reason than being software or virtual: %r'%(what,skipped))
    other=[l for l in stderr.splitlines() if (l.startswith('ANDRODOS_GPU') and not l.startswith('ANDRODOS_GPU_SELECT=')) or l.startswith('ANDRODOS_FRAMEWORK_GPU')]
    require(not other,'%s: the CPU path ran GPU code: %r'%(what,other[:5]))
    return s
def require_software_frames(stderr,what,processes=1):
    """Every frame of the run drawn by software (ViewRootImpl.drawSoftware), presented with GDI."""
    found=frame_stats_all(stderr)
    require(len(found)==processes and all(f['software']>0 and f['hwui']==0 and f['renderer']=='software' and f['presenter']=='gdi' for f in found),
        '%s: frames not drawn by software: %r'%(what,found))
    found[-1]['stages']=require_frame_stages(stderr,what,'software',processes)[-1]
    return found[-1]
def software_window_exemptions(stderr):
    """Owner decision, 15 December 2026 (docs/APP-COMPATIBILITY.md): the
    windows whose software frames the GPU pass does not count. A window is
    exempt only if it asked for software drawing itself, as the original
    framework resolved it: its attributes lack FLAG_HARDWARE_ACCELERATED
    (ANDRODOS_WINDOW_RENDERING hardware_accelerated=0, with the reason: its
    ActivityInfo's flag, or the window's attributes). Every window with that
    layer name must have asked for it. Returns (exempt, unexplained): exempt
    windows with their component, reason and software frames; software frames
    of any other layer, which still fail the pass."""
    from urllib.parse import unquote_plus
    windows={}
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_WINDOW_RENDERING '):continue
        v=key_values(line[len('ANDRODOS_WINDOW_RENDERING '):]);layer=unquote_plus(v.get('layer',''))
        windows.setdefault(layer,[]).append({'component':unquote_plus(v.get('component','-')),'hardware_accelerated':v.get('hardware_accelerated'),
            'activity_hardware_accelerated':v.get('activity_hardware_accelerated'),'reason':v.get('software_requested_by')})
    exempt=[];unexplained={}
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_SOFTWARE_WINDOW_FRAMES '):continue
        v=key_values(line[len('ANDRODOS_SOFTWARE_WINDOW_FRAMES '):]);layer=unquote_plus(v.get('layer',''));frames=int(v.get('frames','-1'))
        seen=windows.get(layer,[])
        if frames>0 and seen and all(w['hardware_accelerated']=='0' and w['reason'] in ('activity-info','window-attributes') for w in seen):
            exempt.append({'layer':layer,'component':seen[0]['component'],'reason':seen[0]['reason'],'software_frames':frames})
        else:unexplained[layer]=unexplained.get(layer,0)+frames
    return exempt,unexplained
def require_hwui_frames(stderr,what,processes=1,software_windows=False):
    """Every frame of the run drawn by HWUI's GL pipeline on its RenderThread,
    presented through EGL. With software_windows (the app matrix's GPU pass):
    except the software frames of windows that asked for software drawing
    (software_window_exemptions); every other frame still HWUI, and readbacks
    (require_shared_frames) never exempt. Returns the frame stats, with the
    exempt windows under 'software_windows'."""
    found=frame_stats_all(stderr)
    exempt,unexplained=software_window_exemptions(stderr) if software_windows else ([],{})
    allowed=sum(e['software_frames'] for e in exempt)
    require(len(found)==processes and all(f['hwui']>0 and f['renderer']=='hwui' and f['presenter']=='egl' for f in found) and
        sum(f['software'] for f in found)==allowed and not unexplained,
        '%s: frames not all drawn by HWUI: %r%s'%(what,found,' (software windows: exempt %r, not exempt %r)'%(exempt,unexplained) if software_windows else ''))
    found[-1]['stages']=require_frame_stages(stderr,what,'hwui',processes)[-1]
    found[-1]['shared_frames']=require_shared_frames(stderr,what,processes)
    if software_windows:found[-1]['software_windows']=exempt
    return found[-1]
def key_values(text):
    return {k:v for k,v in (p.split('=',1) for p in text.split() if '=' in p)}
def gpu_frame_counts(stderr):
    """A6 shared frames: one ANDRODOS_GPU_FRAMES line per GPU process (process end)."""
    found=[]
    for line in stderr.splitlines():
        if not line.startswith('ANDRODOS_GPU_FRAMES='):continue
        v=key_values(line[len('ANDRODOS_GPU_FRAMES='):])
        reads=dict(p.split(':',1) for p in v.get('reads','').split(',') if ':' in p)
        found.append({'shared':int(v.get('shared',-1)),'readback':int(v.get('readback',-1)),'fallback':int(v.get('fallback',-1)),
            'reads':{k:int(x) for k,x in reads.items()},'presenter_readbacks':int(v.get('presenter_readbacks',-1)),'line':line})
    return found
def require_shared_frames(stderr,what,processes=1):
    """A6 (art/framework/GPU-HOST.md "Shared frames"): HWUI's frames reach the
    presenter as shared textures, never read back to the CPU on the way to
    the screen: every swap shared (none read back, none fell back for want of
    a slot), nothing read back to composite or paint (only the window
    manager's capture and readWindow, which ask for pixels), and no readback
    stage in the frame stages. On WARP as on hardware."""
    lines=stderr.splitlines()
    require(sum(1 for l in lines if l.startswith('ANDRODOS_GPU_FRAME_PATH=hwui-shared rows='))>=processes and
        sum(1 for l in lines if l=='ANDRODOS_GPU_FRAME_PATH=presenter-shared')>=processes,
        '%s: frames not shared: %r'%(what,[l for l in lines if l.startswith('ANDRODOS_GPU_FRAME_PATH')][:6]))
    counts=gpu_frame_counts(stderr)
    require(len(counts)==processes and all(c['shared']>0 and c['readback']==0 and c['fallback']==0 and c['reads'].get('compose',-1)==0 for c in counts),
        '%s: a frame was read back on its way to the screen: %r'%(what,counts))
    require(all(s['stages']['readback'] is None for s in frame_stages_all(stderr)),'%s: a readback stage in the frame stages'%what)
    return counts
def shader_cache_stats(stderr):
    """A6 shader cache: the ANDRODOS_GPU_SHADER_CACHE=stats line of each GPU process."""
    found=[]
    for line in stderr.splitlines():
        if line.startswith('ANDRODOS_GPU_SHADER_CACHE=stats '):
            v=key_values(line.split(' ',1)[1]);found.append({k:(v[k] if k=='file' else int(v[k])) for k in v})
    return found
# A5 stability (docs/validation/windows-gpu-processor-pool-2026-12-09.json):
# crash reports named with the builds' code symbols (scripts/crash-symbolize.py).
def crash_symbols(paths):
    spec=importlib.util.spec_from_file_location('crash_symbolize',ROOT/'scripts/crash-symbolize.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module,module.Symbols([p for p in paths or [] if Path(p).is_file()])
WINDOW_STAGES=['Original-window-first-frame-drawn','Original-window-click-handled','Original-window-Hebrew-text-typed','Original-window-keys-handled',
               'Original-window-resized','Original-window-hover-and-wheel','Original-window-closed','Original-window-UI-verified','Framework-threads-quit']
def gpu_window_stress(args,out,count,symbolizer):
    """The fixture's GPU window gate (ANDRODOS_ACTIVITY_HOST=2, ANDRODOS_GPU=warp)
    run count more times. Every run must pass the gate's own checks (every
    stage, HWUI's frames on its RenderThread, the presenter on WARP, every
    readback equal, no EGL error) and none may fault. Each run's log is kept;
    a fault is named with the build's symbols."""
    module,symbols=symbolizer;runs=[]
    for number in range(1,count+1):
        env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='2',ANDRODOS_GPU='warp');env.pop('ANDRODOS_GPU_TEST',None)
        started=time.time();record={'run':number}
        try:
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=300,env=env)
            stderr,record['exit']=proc.stderr,proc.returncode
        except subprocess.TimeoutExpired as error:
            stderr=error.stderr.decode('utf-8','replace') if isinstance(error.stderr,bytes) else (error.stderr or '');record['exit']='timeout'
        record['seconds']=round(time.time()-started,1)
        (out/('gpu-window-stress-%02d.stderr.log'%number)).write_text('\n'.join(l for l in stderr.splitlines() if not l.startswith(('ANDRODOS_WINDOW_FRAME_BMP=','ANDRODOS_WINDOW_FRAME_FULL=')))+'\n',encoding='utf-8')
        record['crash']=module.crash_report(stderr,symbols)
        problems=[]
        if record['exit']!=0:problems.append('exit %s'%record['exit'])
        problems+=['missing stage '+m for m in WINDOW_STAGES if 'ANDRODOS_ACTIVITY_STAGE='+m not in stderr]
        if not ('ANDRODOS_GPU_BRIDGE=installed' in stderr and 'ANDRODOS_GPU_HWUI=installed' in stderr):problems.append('GPU presenter or HWUI not installed')
        if any(x in stderr for x in ('ANDRODOS_GPU_FALLBACK','ANDRODOS_GPU_WINDOW=cpu-fallback','ANDRODOS_GPU_HWUI=cpu-fallback','ANDRODOS_GPU_LOST')):problems.append('fell back to the CPU')
        if any(l.startswith(('ANDRODOS_GPU_SWAP_ERROR','ANDRODOS_GPU_WINDOW_SURFACE_ERROR','ANDRODOS_GPU_HWUI_READBACK_ERROR','ANDRODOS_GPU_HWUI_RESIZE_ERROR','ANDRODOS_GPU_HWUI_EGL_ERROR')) for l in stderr.splitlines()):problems.append('EGL error')
        swaps=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_GPU_HWUI_SWAP=')]
        if not swaps or not all(l.endswith(' thread=RenderThread') for l in swaps):problems.append('frames not swapped on the RenderThread')
        readbacks=[l.split('=',1)[1] for l in stderr.splitlines() if l.startswith('ANDRODOS_GPU_WINDOW_READBACK=')]
        def complete(reading):
            try:
                parts=dict(p.split('=',1) for p in reading.split()[1:]);total=reading.split()[0].split('/')
                desktop=parts['desktop'].split('/');swapchain=parts['swapchain'].split('/')
                return total[0]==total[1] and desktop[0]==desktop[1] and int(desktop[1])>0 and swapchain[0]==swapchain[1]==total[1]
            except (KeyError,ValueError,IndexError):return False
        if not readbacks or not all(complete(r) for r in readbacks):problems.append('GPU-presented pixels differ from the frame')
        try:record['frame_stats']=require_hwui_frames(stderr,'GPU window stress run %d'%number);require_forced_warp(stderr,'GPU window stress run %d'%number)
        except RuntimeError as error:problems.append(str(error))
        if record['crash']:problems.append('native fault')
        record['problems']=problems;record['passed']=not problems;runs.append(record)
        print(json.dumps({'gpu_window_stress':{k:record.get(k) for k in ('run','exit','seconds','passed','problems')},'crash':record['crash'] and record['crash']['summary']}),flush=True)
    return {'count':count,'passed':sum(1 for r in runs if r['passed']),'faulted':sum(1 for r in runs if r['crash']),'runs':runs}
def require_forced_warp(stderr,what,processes=1):
    s=require_single_selection(stderr,what,processes)
    require(s['select']=='warp' and s['reason']=='forced' and s['adapter'].startswith(WARP_ADAPTER),'%s: ANDRODOS_GPU=warp not selected: %s'%(what,s['line']))
    require('ANDRODOS_GPU_LOST' not in stderr,'%s: unexpected GPU device loss'%what)
    return s
class ProductRunUser:
    """Drives run-app as a user does, from outside the engine: finds the app's
    Win32 window, clicks it, reads it back (PrintWindow) and closes it, with
    ordinary window messages from this medium-integrity process."""
    WM_CLOSE,WM_LBUTTONDOWN,WM_LBUTTONUP,MK_LBUTTON=0x10,0x201,0x202,1
    def __init__(self):
        from ctypes import wintypes
        self.w=wintypes;self.user=ctypes.WinDLL('user32',use_last_error=True);self.gdi=ctypes.WinDLL('gdi32',use_last_error=True)
        self.user.FindWindowW.restype=wintypes.HWND;self.user.FindWindowW.argtypes=[wintypes.LPCWSTR,wintypes.LPCWSTR]
        self.user.PostMessageW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM]
        self.user.IsWindowVisible.argtypes=[wintypes.HWND];self.user.IsWindow.argtypes=[wintypes.HWND]
        self.user.GetClientRect.argtypes=[wintypes.HWND,ctypes.POINTER(wintypes.RECT)]
        self.user.GetDC.restype=wintypes.HDC;self.user.GetDC.argtypes=[wintypes.HWND]
        self.user.ReleaseDC.argtypes=[wintypes.HWND,wintypes.HDC]
        self.user.PrintWindow.argtypes=[wintypes.HWND,wintypes.HDC,wintypes.UINT]
        self.gdi.CreateCompatibleDC.restype=wintypes.HDC;self.gdi.CreateCompatibleDC.argtypes=[wintypes.HDC]
        self.gdi.CreateCompatibleBitmap.restype=wintypes.HBITMAP;self.gdi.CreateCompatibleBitmap.argtypes=[wintypes.HDC,ctypes.c_int,ctypes.c_int]
        self.gdi.SelectObject.restype=wintypes.HGDIOBJ;self.gdi.SelectObject.argtypes=[wintypes.HDC,wintypes.HGDIOBJ]
        self.gdi.GetDIBits.argtypes=[wintypes.HDC,wintypes.HBITMAP,wintypes.UINT,wintypes.UINT,ctypes.c_void_p,ctypes.c_void_p,wintypes.UINT]
        self.gdi.DeleteObject.argtypes=[wintypes.HGDIOBJ];self.gdi.DeleteDC.argtypes=[wintypes.HDC]
    def window(self,timeout):
        end=time.time()+timeout
        while time.time()<end:
            h=self.user.FindWindowW('AndroDosWindow',None)
            if h and self.user.IsWindowVisible(h):return h
            time.sleep(0.25)
        return None
    def size(self,h):
        r=self.w.RECT();require(self.user.GetClientRect(h,ctypes.byref(r)),'GetClientRect');return r.right-r.left,r.bottom-r.top
    def click(self,h,x,y,hold=0):
        """hold: seconds the button stays down (games that look at the pointer once a frame miss a click of no length);
        Windows' own pointer is then at that place too, as a user's is: the app hovers there after the release."""
        at=(y<<16)|x
        if hold:self.point(h,x,y)
        down=self.user.PostMessageW(h,self.WM_LBUTTONDOWN,self.MK_LBUTTON,at);time.sleep(hold)
        require(down and self.user.PostMessageW(h,self.WM_LBUTTONUP,0,at),'Post click')
    def point(self,h,x,y):
        at=self.w.POINT(x,y);self.user.ClientToScreen.argtypes=[self.w.HWND,ctypes.POINTER(self.w.POINT)]
        if self.user.ClientToScreen(h,ctypes.byref(at)):self.user.SetCursorPos(at.x,at.y)  # best effort: a session without a desktop has no pointer
    def drag(self,h,x1,y1,x2,y2,seconds=0.6):
        """The pointer pressed at one point, moved to another and released there."""
        self.point(h,x2,y2)
        steps=15;ok=self.user.PostMessageW(h,self.WM_LBUTTONDOWN,self.MK_LBUTTON,(y1<<16)|x1)
        for i in range(1,steps+1):
            time.sleep(seconds/steps)
            ok=self.user.PostMessageW(h,0x200,self.MK_LBUTTON,((y1+(y2-y1)*i//steps)<<16)|(x1+(x2-x1)*i//steps)) and ok
        time.sleep(0.15)
        require(ok and self.user.PostMessageW(h,self.WM_LBUTTONUP,0,(y2<<16)|x2),'Post drag')
    def close(self,h):require(self.user.PostMessageW(h,self.WM_CLOSE,0,0),'Post close')
    def type(self,h,text):
        """Typed text, as the Windows keyboard layout delivers it (WM_CHAR, UTF-16)."""
        data=text.encode('utf-16-le')
        for i in range(0,len(data),2):require(self.user.PostMessageW(h,0x102,int.from_bytes(data[i:i+2],'little'),1),'Post WM_CHAR')
    def key(self,h,vk,hold=0):
        """A key press and release (WM_KEYDOWN/WM_KEYUP) of a virtual-key code; hold: seconds it stays down, as in click."""
        down=self.user.PostMessageW(h,0x100,vk,1);time.sleep(hold)
        require(down and self.user.PostMessageW(h,0x101,vk,0xC0000001),'Post key')
    def capture(self,h,composed=False):
        """The window's client area as a 24-bit BMP (PrintWindow, client only).
        composed: as the desktop composed it (PW_RENDERFULLCONTENT), for
        windows whose frames reach the desktop through a GPU swap chain (GDI
        neither paints nor prints those)."""
        width,height=self.size(h);screen=self.user.GetDC(None);dc=self.gdi.CreateCompatibleDC(screen)
        bitmap=self.gdi.CreateCompatibleBitmap(screen,width,height);old=self.gdi.SelectObject(dc,bitmap)
        try:
            require(self.user.PrintWindow(h,dc,1|(2 if composed else 0)),'PrintWindow')
            stride=(width*3+3)&~3;header=(ctypes.c_uint32*10)(40,width,height,1|(24<<16),0,stride*height,0,0,0,0)
            pixels=ctypes.create_string_buffer(stride*height)
            require(self.gdi.GetDIBits(dc,bitmap,0,height,pixels,header,0)==height,'GetDIBits')
            info=bytes(header);data=pixels.raw
            return b'BM'+(14+40+len(data)).to_bytes(4,'little')+b'\0\0\0\0'+(54).to_bytes(4,'little')+info+data
        finally:
            self.gdi.SelectObject(dc,old);self.gdi.DeleteObject(bitmap);self.gdi.DeleteDC(dc);self.user.ReleaseDC(None,screen)

# Window identity, display density and languages, as the desktop and Windows
# have them (art/framework/WINDOW-HOST.md "Window identity, density and
# languages"): read from outside the app, compared with what the engine and
# the app report.
RTL_LANGUAGES={'ar','fa','he','iw','ur','ps','yi','ji','ug','ckb','dv','sd','syr','nqo'}
def window_identity(h):
    """The app window as the shell has it: its title (GetWindowText), its
    icons (WM_GETICON ICON_BIG and ICON_SMALL, read back as 32-bit pixels)
    and its AppUserModelID (the shell's window property store, which the
    taskbar groups buttons by)."""
    from ctypes import wintypes
    user=ctypes.WinDLL('user32',use_last_error=True);gdi=ctypes.WinDLL('gdi32');shell=ctypes.WinDLL('shell32');ole=ctypes.WinDLL('ole32')
    user.GetWindowTextLengthW.argtypes=[wintypes.HWND];user.GetWindowTextW.argtypes=[wintypes.HWND,wintypes.LPWSTR,ctypes.c_int]
    user.SendMessageTimeoutW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM,wintypes.UINT,wintypes.UINT,ctypes.POINTER(ctypes.c_size_t)]
    user.SendMessageTimeoutW.restype=ctypes.c_size_t
    length=user.GetWindowTextLengthW(h);text=ctypes.create_unicode_buffer(length+2);user.GetWindowTextW(h,text,length+2)
    def icon(kind):
        handle=ctypes.c_size_t(0)
        return handle.value if user.SendMessageTimeoutW(h,0x7F,kind,0,0x2,5000,ctypes.byref(handle)) else 0
    class ICONINFO(ctypes.Structure):_fields_=[('fIcon',wintypes.BOOL),('x',wintypes.DWORD),('y',wintypes.DWORD),('mask',wintypes.HBITMAP),('color',wintypes.HBITMAP)]
    class BITMAP(ctypes.Structure):_fields_=[('type',ctypes.c_long),('width',ctypes.c_long),('height',ctypes.c_long),('stride',ctypes.c_long),('planes',ctypes.c_ushort),('bits',ctypes.c_ushort),('data',ctypes.c_void_p)]
    user.GetIconInfo.argtypes=[ctypes.c_void_p,ctypes.POINTER(ICONINFO)];gdi.GetObjectW.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_void_p]
    gdi.GetDIBits.argtypes=[wintypes.HDC,wintypes.HBITMAP,wintypes.UINT,wintypes.UINT,ctypes.c_void_p,ctypes.c_void_p,wintypes.UINT]
    gdi.CreateCompatibleDC.restype=wintypes.HDC;gdi.CreateCompatibleDC.argtypes=[wintypes.HDC];gdi.DeleteDC.argtypes=[wintypes.HDC];gdi.DeleteObject.argtypes=[ctypes.c_void_p]
    def pixels(handle):
        """{size, rgba rows} of an icon's colour bitmap (GetIconInfo, GetDIBits 32-bit top-down)."""
        if not handle:return None
        info=ICONINFO()
        if not user.GetIconInfo(ctypes.c_void_p(handle),ctypes.byref(info)):return None
        try:
            bitmap=BITMAP()
            if not info.color or not gdi.GetObjectW(info.color,ctypes.sizeof(bitmap),ctypes.byref(bitmap)):return None
            width,height=bitmap.width,bitmap.height;dc=gdi.CreateCompatibleDC(None)
            header=(ctypes.c_uint32*10)(40,width,(-height)&0xffffffff,1|(32<<16),0,width*height*4,0,0,0,0);data=ctypes.create_string_buffer(width*height*4)
            try:require(gdi.GetDIBits(dc,info.color,0,height,data,header,0)==height,'GetDIBits of the window icon')
            finally:gdi.DeleteDC(dc)
            raw=data.raw;rgba=[(raw[i+2],raw[i+1],raw[i],raw[i+3]) for i in range(0,len(raw),4)]
            return {'size':[width,height],'rgba':rgba}
        finally:
            if info.mask:gdi.DeleteObject(info.mask)
            if info.color:gdi.DeleteObject(info.color)
    class GUID(ctypes.Structure):_fields_=[('a',ctypes.c_uint32),('b',ctypes.c_uint16),('c',ctypes.c_uint16),('d',ctypes.c_ubyte*8)]
    class PROPERTYKEY(ctypes.Structure):_fields_=[('fmtid',GUID),('pid',ctypes.c_uint32)]
    class PROPVARIANT(ctypes.Structure):_fields_=[('vt',ctypes.c_ushort),('r1',ctypes.c_ushort),('r2',ctypes.c_ushort),('r3',ctypes.c_ushort),('value',ctypes.c_void_p),('extra',ctypes.c_void_p)]
    def guid(a,b,c,d):return GUID(a,b,c,(ctypes.c_ubyte*8)(*d))
    store=ctypes.c_void_p();app_id=None
    ole.CoInitializeEx(None,0x2)
    iid=guid(0x886d8eeb,0x8cf2,0x4446,[0x8d,0x02,0xcd,0xba,0x1d,0xbd,0xcf,0x99])
    shell.SHGetPropertyStoreForWindow.argtypes=[wintypes.HWND,ctypes.POINTER(GUID),ctypes.POINTER(ctypes.c_void_p)]
    if shell.SHGetPropertyStoreForWindow(h,ctypes.byref(iid),ctypes.byref(store))==0 and store.value:
        table=ctypes.cast(ctypes.cast(store,ctypes.POINTER(ctypes.c_void_p))[0],ctypes.POINTER(ctypes.c_void_p))
        get=ctypes.WINFUNCTYPE(ctypes.c_long,ctypes.c_void_p,ctypes.POINTER(PROPERTYKEY),ctypes.POINTER(PROPVARIANT))(table[5])
        release=ctypes.WINFUNCTYPE(ctypes.c_ulong,ctypes.c_void_p)(table[2])
        key=PROPERTYKEY(guid(0x9F4C2855,0x9F79,0x4B39,[0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3]),5);value=PROPVARIANT()
        if get(store,ctypes.byref(key),ctypes.byref(value))==0:
            app_id=ctypes.wstring_at(value.value) if value.vt==31 and value.value else None
            ole.PropVariantClear(ctypes.byref(value))
        release(store)
    big,small=icon(1),icon(0)
    return {'title':text.value,'icon_big':pixels(big),'icon_small':pixels(small),'app_user_model_id':app_id,'monitor_dpi':window_monitor_dpi(h)}
def window_monitor_dpi(h):
    """The effective DPI (Windows scale x 96) of the monitor the window is on,
    read per-monitor aware (an unaware caller is told 96)."""
    user=ctypes.WinDLL('user32');shcore=ctypes.WinDLL('shcore')
    user.SetThreadDpiAwarenessContext.restype=ctypes.c_void_p;user.SetThreadDpiAwarenessContext.argtypes=[ctypes.c_void_p]
    user.MonitorFromWindow.restype=ctypes.c_void_p;user.MonitorFromWindow.argtypes=[ctypes.c_void_p,ctypes.c_uint32]
    previous=user.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    try:
        x,y=ctypes.c_uint(0),ctypes.c_uint(0)
        require(shcore.GetDpiForMonitor(ctypes.c_void_p(user.MonitorFromWindow(ctypes.c_void_p(h),2)),0,ctypes.byref(x),ctypes.byref(y))==0,'GetDpiForMonitor')
        return x.value
    finally:
        if previous:user.SetThreadDpiAwarenessContext(ctypes.c_void_p(previous))
def android_density(windows_dpi):
    """Android's density for a Windows DPI: 160 x DPI / 96 (100%: 160, 125%: 200, 150%: 240, 200%: 320)."""
    return (windows_dpi*160+48)//96
def windows_ui_languages():
    """The Windows user's display languages (GetUserPreferredUILanguages, MUI_LANGUAGE_NAME)."""
    kernel=ctypes.WinDLL('kernel32',use_last_error=True);count,size=ctypes.c_ulong(0),ctypes.c_ulong(0)
    require(kernel.GetUserPreferredUILanguages(8,ctypes.byref(count),None,ctypes.byref(size)),'GetUserPreferredUILanguages')
    buffer=ctypes.create_unicode_buffer(size.value)
    require(kernel.GetUserPreferredUILanguages(8,ctypes.byref(count),buffer,ctypes.byref(size)),'GetUserPreferredUILanguages')
    return [n for n in ctypes.wstring_at(ctypes.addressof(buffer),size.value).split('\0') if n]
def android_locales(names):
    """What the engine's mapping (HostLocaleManager.fromWindows) must give, as
    LocaleList.toLanguageTags writes it: a sort suffix dropped, the
    pseudo-locales mapped, repeats skipped, en-US for an empty list."""
    out=[]
    for name in names:
        tag=name.strip().split('_')[0]
        tag={'qps-ploc':'en-XA','qps-plocm':'ar-XB'}.get(tag.lower(),tag)
        parts=tag.split('-');norm=[parts[0].lower()]
        for part in parts[1:]:norm.append(part.title() if len(part)==4 else part.upper() if len(part)==2 or part.isdigit() else part.lower())
        tag='-'.join(norm)
        if tag and tag not in out:out.append(tag)
    return out or ['en-US']
def layout_of(tags):return 'rtl' if tags[0].split('-')[0] in RTL_LANGUAGES else 'ltr'
ENGINE_LINES={'ANDRODOS_DISPLAY':re.compile(r'ANDRODOS_DISPLAY windows_dpi=(?P<windows_dpi>\d+) density=(?P<density>\d+) size=(?P<size>\d+x\d+)'),
    'ANDRODOS_LOCALES':re.compile(r'ANDRODOS_LOCALES source=(?P<source>[a-z-]+) windows=(?P<windows>[A-Za-z0-9_;-]*) android=(?P<android>[A-Za-z0-9,-]+) layout=(?P<layout>rtl|ltr)')}
def engine_line(stderr,prefix):
    """The fields of the engine's one line of this kind (ANDRODOS_DISPLAY,
    ANDRODOS_LOCALES), wherever in a line another thread's output left it."""
    found=[m.groupdict() for m in ENGINE_LINES[prefix].finditer(stderr)]
    require(len(found)==1,'expected one %s line, got %r'%(prefix,found))
    return found[0]
def icon_checks(icon,background,foreground):
    """The launcher icon in a window icon: the foreground's colour in the
    middle, the background's colour inside the mask at the left of the
    middle row, the mask applied (a corner not opaque) where alpha is kept."""
    if not icon:return 'no icon'
    width,height=icon['size'];rgba=icon['rgba'];at=lambda x,y:rgba[y*width+x]
    near=lambda p,c:all(abs(a-b)<=40 for a,b in zip(p[:3],c))
    problems=[]
    if not near(at(width//2,height//2),foreground):problems.append('middle %r'%(at(width//2,height//2),))
    if not near(at(max(1,width*3//16),height//2),background):problems.append('left of the middle %r'%(at(max(1,width*3//16),height//2),))
    if any(p[3] for p in rgba):
        # The system's icon mask (a rounded square) leaves the corner pixel at
        # most partly covered (antialiased at 16 pixels); an unmasked icon is opaque there.
        if at(width//2,height//2)[3]!=255 or at(0,0)[3]>=250:problems.append('alpha middle %d corner %d'%(at(width//2,height//2)[3],at(0,0)[3]))
    return '; '.join(problems) if problems else None
# The resource fixture's window (samples/art-resource): its activity's label
# in Hebrew, its adaptive launcher icon's colours (res/drawable/fixture_icon_*).
FIXTURE_TITLE='\u05d7\u05dc\u05d5\u05df \u05d4\u05d1\u05d3\u05d9\u05e7\u05d4 \u05e9\u05dc AndroDos'
FIXTURE_ICON_BACKGROUND=(0x0b,0x6e,0x4f);FIXTURE_ICON_FOREGROUND=(0xff,0xc1,0x07)
def fullwidth_plus_sign(stderr):
    """The system font check's U+FF0B line (fonts_check.cpp): drawn through the fallback as a plus, not tofu."""
    found=re.findall(r'ANDRODOS_FRAMEWORK_GRAPHICS=system-font-fallback-fullwidth-plus-sign ink=(\d+) bounds=(\d+)x(\d+)',stderr)
    require(len(found)==1,'Missing the fullwidth plus sign drawn through the system font fallback')
    return {'ink':int(found[0][0]),'bounds':[int(found[0][1]),int(found[0][2])]}
def require_fidelity(record,stderr,hostenv,what,app_id):
    """The fixture's window and configuration as on a phone set to Hebrew
    (the run states the Windows display languages he-IL;en-US):
    - identity: the window's title is the activity's label in Hebrew, its
      big and small icons are the app's adaptive launcher icon, and its
      AppUserModelID is the app's own (its own taskbar button);
    - density: the engine's display and the app's Configuration and
      DisplayMetrics have 160 x DPI / 96 of the window's monitor;
    - languages: the engine took the stated list, the app's configuration
      has he-IL then en-US and is right to left (its window's views too when
      the app declares android:supportsRtl, which the fixture does not)."""
    identity=record.get('window_identity') or {};rows={}
    problems=[]
    want=lambda ok,text:problems.append(text) if not ok else None
    want(identity.get('title')==FIXTURE_TITLE,'window title %r, expected the activity label %r'%(identity.get('title'),FIXTURE_TITLE))
    want(identity.get('app_user_model_id')=='AndroDos.App.'+app_id,'AppUserModelID %r'%identity.get('app_user_model_id'))
    for kind in ('big','small'):
        want(identity.get('icon_'+kind) and identity['icon_'+kind][0]>=16 and not identity.get('icon_%s_problems'%kind),
            '%s icon %r: %s'%(kind,identity.get('icon_'+kind),identity.get('icon_%s_problems'%kind)))
    marks=[l[l.index('ANDRODOS_WINDOW_IDENTITY '):] for l in stderr.splitlines() if 'ANDRODOS_WINDOW_IDENTITY ' in l]
    want(marks and all(' icon_big=0 ' not in l and ' icon_small=0 ' not in l for l in marks),'engine identity lines %r'%marks[:3])
    want(any('ANDRODOS_WINDOW_APP_ID ' in l and ' set=1' in l for l in stderr.splitlines()),'the engine did not set the AppUserModelID')
    dpi=identity.get('monitor_dpi') or 0;density=android_density(dpi)
    display=engine_line(stderr,'ANDRODOS_DISPLAY')
    want(display.get('windows_dpi')==str(dpi) and display.get('density')==str(density),'engine display %r for monitor DPI %d (density %d)'%(display,dpi,density))
    locales=engine_line(stderr,'ANDRODOS_LOCALES')
    want(locales=={'source':'controller','windows':'he-IL;en-US','android':'he-IL,en-US','layout':'rtl'},'engine locales %r'%locales)
    import urllib.parse
    for line in (hostenv or '').splitlines():
        if '\t' in line:key,value=line.split('\t',1);rows[key]=urllib.parse.unquote(value,errors='replace')
    # The window's views follow the configuration's direction when the app
    # declares android:supportsRtl, as on Android (the fixture does not: left to right).
    window_direction='rtl' if rows.get('java.app.supportsRtl')=='true' else 'ltr'
    for key,expected in {'java.config.densityDpi':str(density),'java.metrics.densityDpi':str(density),'java.config.locales':'he-IL,en-US',
            'java.config.layoutDirection':'rtl','java.window.layoutDirection':window_direction,'java.locales.default':'he-IL,en-US','java.window.title':FIXTURE_TITLE}.items():
        want(rows.get(key)==expected,'app %s=%r, expected %r'%(key,rows.get(key),expected))
    require(not problems,'%s: window identity, density or languages differ:\n  %s'%(what,'\n  '.join(problems)))
    return {'title':identity.get('title'),'app_user_model_id':identity.get('app_user_model_id'),'monitor_dpi':dpi,'density':density,
        'icons':[identity.get('icon_big'),identity.get('icon_small')],'locales':locales,'app':{k:rows.get(k) for k in sorted(rows) if k.startswith(('java.config.','java.metrics.','java.window.','java.locale'))}}
def stage_system_fonts(system,apk):
    """Stages the read-only /system of the runtime: the system font
    configuration (art/framework/system/fonts.xml) and the checked fonts it
    names with their licenses from the signed resource APK (font-data.lock.json,
    verified by the caller)."""
    root=Path(__file__).resolve().parents[1]
    require(not system.exists(),'Unexpected preexisting system mount')
    (system/'fonts').mkdir(parents=True);(system/'etc').mkdir()
    staged=[]
    def stage(relative,data):
        (system/relative).write_bytes(data);staged.append({'file':'system/'+relative,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest()})
    xml=(root/'art/framework/system/fonts.xml').read_bytes()
    stage('etc/fonts.xml',xml);stage('etc/font_fallback.xml',xml)
    with zipfile.ZipFile(apk) as archive:
        # A font's file on the system is named as its family; its asset is that name in small letters.
        names=sorted(set(re.findall(r'(\w+)\.ttf',xml.decode('utf-8'))));assets={name.lower() for name in names}
        require(assets=={row['asset'].split('/')[1] for row in json.loads((root/'art/framework/font-data.lock.json').read_text())['files']},'fonts.xml names other fonts than font-data.lock.json has')
        for name in names:
            asset=name.lower()
            stage('fonts/'+name+'.ttf',archive.read('assets/fonts/'+asset+'/font.ttf'))
            stage('fonts/'+name+'-OFL.txt',archive.read('assets/fonts/'+asset+'/OFL.txt'))
    return staged

# The fixture's math library on the original bionic libm.so: the exact bits
# Google's libm.so gives on Android 16 x86_64 (its own linker64 and libc.so;
# the source-built libm.so gives the same, scripts/bionic-libm-compare.py).
FIXTURE_MATH=('sin=3fc22b9252dc614d cos=3fe87996529f9d93 tan=400cd11b1696e97e exp=3fa3da368521902d log=4002cf9dd4b12035 '
    'log10=40105db618083a9e pow=403dac93f32d18dd atan2=bff07c6c6947a6a8 cbrt=c00825b1b6bac03b hypot=4014e16fdacff937 '
    'sinh=3ff06c9ccd5b6af8 tanh=bfd8511573c242d6 expm1=3ee4f8bc681cdfb6 log1p=bfd6d3c324e13f4e erf=3fe0a7ef5c18edd2 '
    'lgamma=bfaccbf9f5ed0f20 signgam=-1 tgamma=40274371e7866c65 fmod=3ffb333333333358 asin=3fd585ff6e341c3e '
    'acosh=3ff6ce81ff1a70f3 sinf=bf07a358 expf=3e647c3c logf=3ffd9175 powf=42fa19d9 cosf=3f780aa5')

# The fixture's zlib library on Android's original libz.so: what Google's
# libz.so gives on Android 16 x86_64 (its own linker64 and libc.so; the
# source-built libz.so gives the same, scripts/bionic-libz-compare.py).
FIXTURE_ZLIB='crc32=ac6e4f06 adler32=8586bebe deflate6=8631 deflate6_crc32=61ce5577 rc=0,0 roundtrip=ok version=1.3.0.1-motley'

# What Android tells an app of the network (samples/art-resource/ConnectivityProbe.java), with network access and without.
CONNECTIVITY={True:'active=true info=true wifi=CONNECTED networks=1 internet=true validated=true transport=true address=true radio=true'
                   ' callback=available,capabilities,link,open cellular=unavailable broadcast=true,connected bound=true',
              False:'active=false info=false wifi=DISCONNECTED networks=0 internet=false validated=false transport=false address=false radio=false'
                    ' callback=none cellular=unavailable broadcast=true,none'}
# The fixture's C library suite (samples/art-resource/jni/fixturelibc.c) over
# the original bionic libc.so: what Google's libc.so gives on Android 16 x86_64
# (its own linker64; the source-built libc.so gives the same on Linux,
# scripts/bionic-libc-compare.py, which checks this value every run).
FIXTURE_LIBC=('printf=0d367c3ec41a9e27 strings=41ad36064dc241ce locale=1040b3b63abd2a8d malloc=47292e0710eb6197 threads=6f1520137b4d9401 '
    'time=e1a4f68c10007f9a files=90c19bdb5f90ef2f sort=5b4dc6b38198d87c strtod=d0f0643dbf775ed9 misc=950a636c4859c6e2')

# The fixture's native-gaps suite (samples/art-resource/jni/fixturesys.c: sockets, readiness,
# record locks with SQLite in WAL mode, signal handlers) over the original libc.so: what Google's
# libc.so gives on Android 16 x86_64 under the Linux kernel (its own linker64; the source-built
# libc.so gives the same there, scripts/bionic-libc-compare.py, which checks this value every run).
FIXTURE_SYS=('net=bd41069901dc4fa4 poll=c116cd443fbb8264 locks=692a4a89ef2b620b sqlite=4559458018d81ce9 signals=da01850aae8aac16')

# The fixture's ELF TLS library (samples/art-resource/jni/fixturetls.c: general- and
# local-dynamic thread-local variables through libc's __tls_get_addr, four threads): its exact
# text, as Google's linker64 and libc.so give it on Linux (scripts/bionic-libc-compare.py).
FIXTURE_TLS=('main_initial=1 workers=1:1042:499500:worker-0,1:2042:999000:worker-1,1:3042:1498500:worker-2,1:4042:1998000:worker-3 '
    'aligned=1111 distinct=1 caller_kept=7,-1,caller')

def stage_system_bionic(system,bionic):
    """Stages the original bionic system libraries in /system/lib64: libm.so
    (scripts/bionic-libm-build.py, output in `bionic`) and libz.so
    (scripts/bionic-libz-build.py, output in `bionic`/libz). Each build report
    must show the pinned output and the passed comparison with Google's
    library, each file must have the pinned hash, and the engine must pin the
    same hash."""
    root=Path(__file__).resolve().parents[1];sandbox=(root/'engine/src/sandbox.cpp').read_text();staged=[]
    (system/'lib64').mkdir(parents=True,exist_ok=False)
    for name,lock_file,build in [('libm.so','bionic-libm-inputs.lock.json',bionic),('libz.so','bionic-libz-inputs.lock.json',bionic/'libz')]:
        lock=json.loads((root/'art/framework'/lock_file).read_text());report=json.loads((build/'report.json').read_text())
        require(report.get('built') is True and report.get('output_pinned') is True and report['output']['sha256']==lock['output']['sha256'],name+' build not pinned')
        comparison=report.get('google_comparison') or {}
        require(comparison.get('passed') is True,'%s lacks the passed comparison with Google\'s %s'%(name,name))
        data=(build/name).read_bytes();require(hashlib.sha256(data).hexdigest()==lock['output']['sha256'],'Changed '+name)
        require('"%s"'%lock['output']['sha256'] in sandbox,'The engine\'s %s pin differs from the lock'%name)
        (system/'lib64'/name).write_bytes(data)
        staged.append({'file':'system/lib64/'+name,'bytes':len(data),'sha256':lock['output']['sha256'],
                       'google_comparison':{k:comparison[k] for k in ('passed','functions_tested','cases','lines','differences_count','unexplained_differences') if k in comparison}})
    # A4 original libc (art/windows/NDK-HOST.md): libc.so and libdl.so built from AOSP source
    # (scripts/bionic-libc-build.py, output in `bionic`/libc) with the AndroDos loader glue
    # ld-android.so; the build must be pinned and its comparison with Google's passed
    # (interface, the fixture's suite on Linux, the rewrite coverage).
    lock=json.loads((root/'art/framework/bionic-libc-inputs.lock.json').read_text());build=bionic/'libc'
    report=json.loads((build/'report.json').read_text());comparison=report.get('google_comparison') or {}
    require(report.get('built') is True and report.get('output_pinned') is True,'libc.so build not pinned')
    require(comparison.get('passed') is True,'libc.so lacks the passed comparison with Google\'s libc.so')
    for name,row in sorted(lock['outputs'].items()):
        data=(build/name).read_bytes();require(hashlib.sha256(data).hexdigest()==row['sha256'] and len(data)==row['bytes'],'Changed '+name)
        require('"%s"'%row['sha256'] in sandbox,'The engine\'s %s pin differs from the lock'%name)
        (system/'lib64'/name).write_bytes(data)
        staged.append({'file':'system/lib64/'+name,'bytes':len(data),'sha256':row['sha256'],
                       'google_comparison':{k:comparison.get(k) for k in ('passed','interface','suite','rewrite_coverage')} if name!='ld-android.so' else 'AndroDos loader glue'})
    return staged+stage_arm(system,bionic/'arm64',sandbox,'arm64','aarch64-linux-android')+stage_translator(system,bionic/'arm64')+\
        stage_arm(system,bionic/'arm',sandbox,'arm','armv7a-linux-androideabi')

def stage_arm(system,build,sandbox,arch,triple):
    """What an app whose native code is for one ARM ABI only needs (docs/ARM-TRANSLATION.md),
    from `bionic`/arm64 or `bionic`/arm (`sandbox`: the engine's source, which must pin the same hashes): the same bionic libraries built for that
    processor (libm.so there, libz.so in libz, the others in libc), in /system/lib64/arm64 or /arm."""
    root=Path(__file__).resolve().parents[1];staged=[]
    locks={n:json.loads((root/'art/framework'/('bionic-%s-inputs.lock.json'%n)).read_text()) for n in ('libm','libz','libc')}
    rows=[(build,'libm.so',locks['libm']['output_'+arch]),(build/'libz','libz.so',locks['libz']['output_'+arch])]+\
        [(build/'libc',name,row) for name,row in sorted(locks['libc']['outputs_'+arch].items())]
    (system/'lib64'/arch).mkdir(parents=True,exist_ok=False)
    for folder,name,row in rows:
        report=json.loads((folder/'report.json').read_text());data=(folder/name).read_bytes()
        require(report.get('built') is True and report.get('output_pinned') is True and str(report.get('target')).startswith(triple),'%s %s build not pinned'%(arch,name))
        require(hashlib.sha256(data).hexdigest()==row['sha256'] and len(data)==row['bytes'],'Changed %s %s'%(arch,name))
        require('"%s"'%row['sha256'] in sandbox,'The engine\'s %s %s pin differs from the lock'%(arch,name))
        (system/'lib64'/arch/name).write_bytes(data)
        staged.append({'file':'system/lib64/%s/%s'%(arch,name),'bytes':len(data),'sha256':row['sha256']})
    return staged

def stage_translator(system,build):
    """AndroDosArm.dll (scripts/arm64-translator-build.py, in `bionic`/arm64/translator), beside the runtime's own libraries."""
    root=Path(__file__).resolve().parents[1]
    lock=root/'art/windows/arm/dynarmic.lock.json';report=json.loads((build/'translator/report.json').read_text())
    data=(build/'translator/AndroDosArm.dll').read_bytes()
    require(report.get('built') is True and report.get('lock_sha256')==sha(lock) and report['output']['sha256']==hashlib.sha256(data).hexdigest(),
            'AndroDosArm.dll must be built from the pinned lock')
    (system.parent/'AndroDosArm.dll').write_bytes(data)
    return [{'file':'AndroDosArm.dll','bytes':len(data),'sha256':report['output']['sha256']}]

PROVIDER_PACKAGE='com.androdos.webview'

def provider_package_records(apk_bytes):
    """The records of an AndroDos package (engine/src/sandbox.cpp,
    stage_provider_package): the signed provider package's bytes in order,
    each zip entry's local header and data (classes.dex, resources.arsc,
    AndroidManifest.xml, res/...), then the APK signing block, the central
    directory and its end. Together they are exactly the package's bytes."""
    import io,struct,zipfile
    data=apk_bytes;records=[];at=0
    with zipfile.ZipFile(io.BytesIO(data)) as z:infos=sorted(z.infolist(),key=lambda i:i.header_offset)
    end=data.rfind(b'PK\x05\x06');require(end>0,'No end of central directory')
    central=struct.unpack_from('<I',data,end+16)[0]
    def add(name,start,stop):
        nonlocal at
        if start>at:records.append((start-at,'gap'));at=start
        require(start==at and stop>=start,'Package records out of order at %s'%name)
        if stop>start:records.append((stop-start,name))
        at=stop
    for info in infos:
        require(data[info.header_offset:info.header_offset+4]==b'PK\x03\x04','Bad local header '+info.filename)
        n,e=struct.unpack_from('<HH',data,info.header_offset+26);body=info.header_offset+30+n+e
        name=info.filename.replace(' ','_')
        add('header:'+name,info.header_offset,body);add('entry:'+name,body,body+info.compress_size)
        if info.flag_bits&8:
            descriptor=16 if data[at:at+4]==b'PK\x07\x08' else 12
            add('descriptor:'+name,at,at+descriptor)
    add('apk-signing-block',at,central);add('central-directory',central,end);add('end-of-central-directory',end,len(data))
    return records

def write_provider_package(apk,destination):
    """The WebView provider in the AndroDos package format the installed
    product ships (docs/INSTALLER.md "WebView"): no APK or ZIP file; its
    header pins the provider package's size and SHA-256, which the engine
    checks before it stages the package for an app."""
    data=Path(apk).read_bytes();records=provider_package_records(data);digest=hashlib.sha256(data).hexdigest()
    require(sum(n for n,_ in records)==len(data),'Package records do not cover the provider')
    head='ANDRODOS-PACKAGE 1\npackage %s output AndroDosWebView.apk bytes %d sha256 %s records %d\n'%(PROVIDER_PACKAGE,len(data),digest,len(records))
    head+=''.join('%d %s\n'%(n,name) for n,name in records)
    Path(destination).write_bytes(head.encode('ascii')+data)
    return {'file':Path(destination).name,'records':len(records),'package_sha256':digest,'package_bytes':len(data),
            'dex':[name[6:] for _,name in records if name.startswith('entry:') and name.endswith('.dex')],
            'resources':any(name=='entry:resources.arsc' for _,name in records)}

def stage_webview_provider(system,provider,bridge,framework):
    """Stages the WebView provider in the runtime's read-only /system, as a
    system app (art/framework/WEBVIEW-HOST.md): its package
    (scripts/webview-provider-build.py, built against this Framework
    conversion and v2-signed) in the AndroDos package format (no APK file:
    write_provider_package; the engine checks its pinned SHA-256 and stages
    the package for the app) and its native library AndroDosWebView2.dll with
    the WebView2 SDK's licence notice (scripts/webview-bridge-windows-build.py,
    from the pinned SDK). Each file must have its build report's hash."""
    root=Path(__file__).resolve().parents[1]
    preport=json.loads((provider/'report.json').read_text());breport=json.loads((bridge/'report.json').read_text())
    require(preport.get('built') is True and preport.get('official_apk_v2_verified') is True and
        preport['framework_build_report_sha256']==sha(Path(framework)/'report.json'),'WebView provider not built against this Framework')
    apk=provider/preport['output']['file'];require(sha(apk)==preport['output']['sha256'],'Changed WebView provider APK')
    require(breport.get('built') is True and breport['lock_sha256']==sha(root/'art/framework/webview2-sdk.lock.json'),'WebView2 bridge not built from the pinned SDK')
    dll=bridge/breport['output']['file'];notice=bridge/breport['notice']['file']
    require(sha(dll)==breport['output']['sha256'] and sha(notice)==breport['notice']['sha256'],'Changed WebView2 bridge')
    target=system/'app/AndroDosWebView';(target/'lib/x86_64').mkdir(parents=True,exist_ok=False)
    package=write_provider_package(apk,target/'AndroDosWebView.adpkg')
    require(package['package_sha256']==preport['output']['sha256'],'The provider package does not pin the verified provider')
    shutil.copyfile(dll,target/'lib/x86_64/AndroDosWebView2.dll')
    shutil.copyfile(notice,target/'NOTICE.WebView2-SDK.txt')
    return {'package':{'file':'system/app/AndroDosWebView/AndroDosWebView.adpkg','sha256':sha(target/'AndroDosWebView.adpkg'),'records':package['records'],
                       'pinned_sha256':package['package_sha256'],'pinned_bytes':package['package_bytes'],'dex':package['dex'],'resources':package['resources'],
                       'certificate_sha256':preport['certificate_sha256']},
            'library':{'file':'system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll','sha256':breport['output']['sha256']},
            'notice':'system/app/AndroDosWebView/NOTICE.WebView2-SDK.txt','sdk':breport['sdk']}

def require_one_process_job(proof,what):
    """An app that does not use WebView keeps the one-process job: it never
    asked for WebView2 and the engine never widened its job."""
    w=(proof or {}).get('webview')
    require(isinstance(w,dict) and w.get('requested') is False and w.get('widened') is False and w.get('job_process_limit')==1
        and not w.get('killed') and w.get('allowed_processes')==0,'%s: the job did not stay at one process: %r'%(what,w))
    return w

def start_record(stderr):
    """Where the time of one start went and which copy of the runtime it ran
    from (engine/SHARED-RUNTIME.md): the engine's ANDRODOS_RUNTIME_COPY and
    ANDRODOS_START_TIMES lines. Recorded, never judged by a time."""
    import re
    record={}
    for key,prefix in (('runtime_copy','ANDRODOS_RUNTIME_COPY '),('start_times','ANDRODOS_START_TIMES ')):
        lines=[l for l in stderr.splitlines() if l.startswith(prefix)]
        record[key]={k:v.strip('"') if v.startswith('"') else int(v) if re.fullmatch(r'-?\d+',v) else v
            for k,v in re.findall(r'(\w+)=("[^"]*"|\S+)',lines[-1])} if lines else None
    return record
def jit_record(stderr,data,out,name):
    """A6 M-c: what ART's JIT did in one app process. ART's own code cache report
    (JitCodeCache::Dump, ANDRODOS_JIT_ART lines), the app's methods whose entry
    point is JIT code (ANDRODOS_JIT), and the TEB-slot code gate over every JIT
    code body the process wrote to its data directory (ANDRODOS_JIT_CODE_DUMP=1)."""
    import importlib.util,re
    lines=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_JIT')]
    record={'lines':[l for l in lines if not l.startswith('ANDRODOS_JIT_APP_METHOD ')],
            'app_method_sample':[l.split(' ',1)[1] for l in lines if l.startswith('ANDRODOS_JIT_APP_METHOD ')]}
    for l in lines:
        if l.startswith('ANDRODOS_JIT enabled='):record['status']={k:int(v) for k,v in (kv.split('=',1) for kv in l.split()[1:])}
    art='\n'.join(l[len('ANDRODOS_JIT_ART '):] for l in lines if l.startswith('ANDRODOS_JIT_ART '))
    def number(label):
        found=re.search(re.escape(label)+r': (\d+)',art);return int(found.group(1)) if found else None
    size=re.search(r'Current JIT code cache size \(used / resident\): (\d+)KB / (\d+)KB',art)
    data_size=re.search(r'Current JIT data cache size \(used / resident\): (\d+)KB / (\d+)KB',art)
    record['art']={'code_cache_used_kb':int(size.group(1)) if size else None,'code_cache_resident_kb':int(size.group(2)) if size else None,
        'data_cache_used_kb':int(data_size.group(1)) if data_size else None,
        'entries':number('Current number of JIT code cache entries'),'jni_stub_entries':number('Current number of JIT JNI stub entries'),
        'baseline_compilations':number('Total number of JIT baseline compilations'),
        'optimized_compilations':number('Total number of JIT optimized compilations'),
        'osr_compilations':number('Total number of JIT compilations for on stack replacement'),
        'collections':number('Total number of JIT code cache collections')}
    dump=Path(data)/'androdos-jit-code.bin'
    if dump.is_file():
        copy=Path(out)/(name+'-jit-code.bin');shutil.copyfile(dump,copy);dump.unlink()
        spec=importlib.util.spec_from_file_location('art_compiler_code_gate',Path(__file__).resolve().parent/'art-compiler-code-gate.py')
        gate=importlib.util.module_from_spec(spec);spec.loader.exec_module(gate)
        try:record['gate']=gate.check_jit_dump(gate.find_objdump(None),copy,Path(out)/(name+'-jit-code.txt'))
        except Exception as error:record['gate']={'error':'%s: %s'%(type(error).__name__,error)}
    a=record['art'];g=record.get('gate') or {}
    compilations=sum(a[k] or 0 for k in ('baseline_compilations','optimized_compilations','osr_compilations'))
    record['passed']=bool(record.get('status',{}).get('enabled')==1 and a['code_cache_used_kb'] is not None and compilations>0
        and g.get('bodies',0)>0 and g.get('slot_loads',0)>0 and not g.get('violations',[None]) and not g.get('error'))
    record['app_methods']=record.get('status',{}).get('app_methods',0)
    return record

def remove_data(root,seconds=30):
    """The data of a run, with files the app made read-only: Windows deletes
    none of them until the attribute is gone (as the program's own
    FileTree.Delete). Data that stays is said here and not by the next run."""
    def writable(remove,path,_):
        try:os.chmod(path,0o700);remove(path)
        except OSError:pass
    end=time.time()+seconds
    while True:
        shutil.rmtree(root,onerror=writable)
        if not Path(root).exists():return
        require(time.time()<end,'data of an earlier run is left: %r'%[str(p) for p in Path(root).rglob('*')][:5])
        time.sleep(1)

def delete_app_profile(name):
    """Removes an AppContainer profile registration (DeleteAppContainerProfile)."""
    userenv=ctypes.WinDLL('userenv');userenv.DeleteAppContainerProfile.argtypes=[ctypes.c_wchar_p];userenv.DeleteAppContainerProfile.restype=ctypes.c_long
    return userenv.DeleteAppContainerProfile(name)

def keystore_files(directory,app_id):
    """The host keystore's files after a run: the master key is a DPAPI blob
    (CRYPTPROTECT version 1, provider df9d8cd0-1501-11d1-8c7a-00c04fc297eb),
    the key store is AES-GCM sealed (no alias in clear). This process (the same
    Windows user) also unprotects the master key, recording only its length."""
    master=directory/'androdos-master.key';keys=directory/'androdos-keys.bin'
    row={'master_bytes':master.stat().st_size if master.exists() else None,'keys_bytes':keys.stat().st_size if keys.exists() else None}
    m=master.read_bytes() if master.exists() else b'';k=keys.read_bytes() if keys.exists() else b''
    provider=bytes.fromhex('d08c9ddf0115d1118c7a00c04fc297eb')
    row['master_dpapi']=m[:8]==b'ADKM\x01\x01\x00\x00' and m[8:12]==b'\x01\x00\x00\x00' and m[12:28]==provider
    row['keys_sealed']=k[:8]==b'ADKS\x01\x01\x00\x00' and len(k)>36 and b'fixture-aes' not in k and b'fixture-ec' not in k and b'PRIVATE' not in k
    try:
        class Blob(ctypes.Structure):_fields_=[('cbData',ctypes.c_uint32),('pbData',ctypes.POINTER(ctypes.c_char))]
        def blob(data):
            buffer=ctypes.create_string_buffer(data,len(data));return Blob(len(data),ctypes.cast(buffer,ctypes.POINTER(ctypes.c_char))),buffer
        crypt32=ctypes.WinDLL('crypt32.dll');source,keep1=blob(m[8:]);salt,keep2=blob(('AndroDos keystore '+app_id).encode());plain=Blob()
        if crypt32.CryptUnprotectData(ctypes.byref(source),None,ctypes.byref(salt),None,None,1,ctypes.byref(plain)):
            row['master_unprotected_bytes']=plain.cbData;ctypes.memset(plain.pbData,0,plain.cbData);ctypes.windll.kernel32.LocalFree(plain.pbData)
        else:row['master_unprotect_error']=ctypes.GetLastError()
    except Exception as error:row['master_unprotect_error']=str(error)
    return row

def audio_tone_sha256():
    """SHA-256 of the fixture's tone (AudioProbe.tone): computed here, independently of the app."""
    data=bytearray()
    for i in range(24000):
        phase=i%100;left=(phase if phase<50 else 100-phase)*655-16375
        data+=struct.pack('<hh',left,-(left//2) if left>=0 else (-left)//2)
    return hashlib.sha256(bytes(data)).hexdigest()
def audio_clip_sha256():
    """SHA-256 of the fixture's static clip (AudioProbe.clip)."""
    return hashlib.sha256(b''.join(struct.pack('<h',6000+i if (i//50)%2==0 else -6000-i) for i in range(4800))).hexdigest()
def expected_audio_line():
    return ('track=initialized play=playing written=24000 marker=24000 periods=5 main=true position=24000 timestamp=ok '
            'music-active=true stopped=0 released=true focus=granted focus-changes=[-2, 1] abandon=granted volume=5/15 '
            'rate=48000 frames-per-buffer=480 sha256=%s static=no-data/initialized static-written=4800 static-marker=4800 '
            'static-position=4800 static-sha256=%s')%(audio_tone_sha256(),audio_clip_sha256())
def audio_host_check(lines):
    """The host audio server's own report (stderr): the bytes each track gave
    the server and what the renderer received, compared with the tone."""
    tone,clip=audio_tone_sha256(),audio_clip_sha256()
    output=[l for l in lines if l.startswith('ANDRODOS_AUDIO_OUTPUT ')]
    require(len(output)==1,'audio: expected one output line: %r'%lines)
    fields=dict(x.split('=',1) for x in output[0].split()[1:])
    require(fields['sink'] in ('wasapi','capture') and fields['rate']=='48000' and fields['channels']=='2','audio: unexpected output: %r'%output)
    stream='ANDRODOS_AUDIO_TRACK id=1 rate=48000 channels=2 format=0x1 mode=stream frames=24000 sha256=%s '%tone
    static='ANDRODOS_AUDIO_TRACK id=2 rate=44100 channels=1 format=0x1 mode=static frames=4800 sha256=%s '%clip
    require(any(l.startswith(stream) for l in lines),'audio: the server did not receive the tone exactly: %r'%lines)
    require(any(l.startswith(static) for l in lines),'audio: the server did not receive the static clip exactly: %r'%lines)
    renders=[l for l in lines if l.startswith('ANDRODOS_AUDIO_RENDER ')]
    require(renders and (' track_frames=24000 track_sha256=%s'%tone) in renders[0] and renders[0].startswith('ANDRODOS_AUDIO_RENDER sink=%s '%fields['sink']),
        'audio: the renderer did not receive the tone unchanged: %r'%renders)
    return {'sink':fields['sink'],'output':output[0],'renders':renders,'tone_sha256':tone,'clip_sha256':clip}
# Media host milestone 2 (art/framework/MEDIA-HOST.md): the decoders the
# engine must report (MediaCodecList), each with its media type, the decoder
# each test sound must go through, and the reference PCM (the same original
# decoders built for Linux, media-codec-build.py --reference-media).
MEDIA_DECODERS={'c2.android.aac.decoder':'audio/mp4a-latm','c2.android.mp3.decoder':'audio/mpeg','c2.android.opus.decoder':'audio/opus',
                'c2.android.vorbis.decoder':'audio/vorbis','c2.android.flac.decoder':'audio/flac','c2.android.raw.decoder':'audio/raw'}
MEDIA_FILES={'tone-aac.m4a':'c2.android.aac.decoder','tone-mp3.mp3':'c2.android.mp3.decoder','tone-opus.ogg':'c2.android.opus.decoder',
             'tone-vorbis.ogg':'c2.android.vorbis.decoder','tone-flac.mp4':'c2.android.flac.decoder','tone-flac.flac':'c2.android.raw.decoder',
             'tone-pcm.wav':'c2.android.raw.decoder'}
MEDIA_REFERENCE={}
# Media host milestone 3: the video decoders (MediaCodecList), the decoder of
# each video clip (art/framework/media-video-fixture.lock.json), and the clips
# with a sound track (the reference also decodes it, as NAME#audio).
VIDEO_DECODERS={'c2.android.avc.decoder':'video/avc','c2.android.vp8.decoder':'video/x-vnd.on2.vp8',
                'c2.android.vp9.decoder':'video/x-vnd.on2.vp9','c2.android.av1.decoder':'video/av01'}
VIDEO_FILES={'clip-avc.mp4':'c2.android.avc.decoder','clip-vp8.webm':'c2.android.vp8.decoder','clip-vp9.webm':'c2.android.vp9.decoder',
             'clip-av1.mp4':'c2.android.av1.decoder'}
VIDEO_SOUNDS={'clip-avc.mp4#audio':'c2.android.aac.decoder'}
VIDEO_KEYS=('mime','decoder','width','height','frames','first_us','last_us','ordered','buffer_bytes','buffer_sha256','image_bytes','image_sha256','times_sha256')
def reference_rows(text):
    """media-codec-reference's lines (media-codec-build.py parse_reference): sounds and video clips."""
    rows={}
    for line in text.splitlines():
        m=re.match(r'^(\S+) mime=(\S+) decoder=(\S+) rate=(\d+) channels=(\d+) bytes=(\d+) sha256=([0-9a-f]{64})$',line)
        if m:rows[Path(m.group(1)).name]={'mime':m.group(2),'decoder':m.group(3),'rate':int(m.group(4)),'channels':int(m.group(5)),'bytes':int(m.group(6)),'sha256':m.group(7)}
        m=re.match(r'^(\S+) mime=(\S+) decoder=(\S+) width=(\d+) height=(\d+) frames=(\d+) first_us=(-?\d+) last_us=(-?\d+) ordered=([01]) '
                   r'buffer_bytes=(\d+) buffer_sha256=([0-9a-f]{64}) image_bytes=(\d+) image_sha256=([0-9a-f]{64}) times_sha256=([0-9a-f]{64})$',line)
        if m:
            g=m.groups()
            rows[Path(g[0]).name]={'mime':g[1],'decoder':g[2],'width':int(g[3]),'height':int(g[4]),'frames':int(g[5]),'first_us':int(g[6]),'last_us':int(g[7]),
                                   'ordered':g[8]=='1','buffer_bytes':int(g[9]),'buffer_sha256':g[10],'image_bytes':int(g[11]),'image_sha256':g[12],'times_sha256':g[13]}
    return rows
def media_reference_check(exe,media_dirs,out):
    """The Windows build of the decoders, outside the app (media-codec-reference.exe):
    every test sound decodes to the Linux reference's PCM, and every video clip
    to the Linux reference's pictures (milestone 3), bit for bit."""
    files=sorted((f for d in media_dirs for f in Path(d).iterdir()),key=lambda f:f.name)
    proc=subprocess.run([str(exe),*map(str,files)],capture_output=True,text=True,timeout=600)
    (out/'media-reference-windows.log').write_text('exit=%d (0x%08x)\n'%(proc.returncode,proc.returncode&0xffffffff)+proc.stdout+proc.stderr,encoding='utf-8')
    rows=reference_rows(proc.stdout)
    require(proc.returncode==0 and sorted(rows)==sorted(MEDIA_REFERENCE),'media: the Windows decoders did not decode every sound and clip (exit 0x%08x): %r %r'%(
        proc.returncode&0xffffffff,proc.stdout[-3000:],proc.stderr[-2000:]))
    for name,row in rows.items():
        # ffmpeg_image_sha256: FFmpeg's own decode, recorded by the Linux job (equal to image_sha256 there).
        want={k:v for k,v in MEDIA_REFERENCE[name].items() if k!='ffmpeg_image_sha256'}
        require(row==want,'media: %s decodes differently on Windows than on Linux: %r vs %r'%(name,row,want))
    return rows
MEDIA_REMUX={}
MEDIA_REMUX_DECODE={}
def video_check(text):
    """The app's video.txt (VideoProbe.java, MEDIA-HOST.md milestone 3) against
    the Linux reference: the video decoders MediaCodecList reports; every clip
    decoded through MediaExtractor and MediaCodec to byte buffers gives the
    reference's client buffers, pictures (read through Image planes; FFmpeg's
    own decoders give the same pictures, checked by the Linux job) and
    presentation times, bit for bit; MediaMuxer remuxes the AVC clip to MP4 and
    the VP9 clip to WebM with every sample's data unchanged and the times the
    Linux build of the same writers stores, and the remuxed AVC decodes to the
    original's pictures."""
    require(text and not text.startswith('error='),'video: the app failed: %r'%text)
    lines=text.strip().split('\n')
    require(lines[0].startswith('video-codecs='),'video: no codec list: %r'%lines[0])
    listed={}
    for entry in lines[0][len('video-codecs='):].split(','):
        parts=entry.split(':');listed[parts[0]]=parts[1:]
    encoders={name:listed.pop(name) for name,parts in list(listed.items()) if 'encoder' in parts}
    require(sorted(encoders)==sorted(n for n,t in expected_encoders().items() if t.startswith('video/')),'video: MediaCodecList reports the encoders %r'%sorted(encoders))
    for name,parts in encoders.items():
        require(parts[0]=='video/avc/1920x1920' and '320x240=true' in parts and 'flexible=true' in parts and 'software' not in parts and
                any(p.startswith('profiles=') and int(p[len('profiles='):])>0 for p in parts),'video: %s listed as %r'%(name,parts))
    require(sorted(listed)==sorted(VIDEO_DECODERS),'video: MediaCodecList reports %r'%sorted(listed))
    for name,parts in listed.items():
        media_type,_,size=parts[0].rpartition('/')
        width,_,height=size.partition('x')
        require(media_type==VIDEO_DECODERS[name] and int(width)>=320 and int(height)>=240 and '320x240=true' in parts and
                'flexible=true' in parts and parts[-1]=='software' and 'encoder' not in parts and
                any(p.startswith('profiles=') and int(p[len('profiles='):])>0 for p in parts),'video: %s listed as %r'%(name,parts))
    decoded={}
    for line in lines[1:]:
        if line.startswith('video='):
            fields=dict(x.split('=',1) for x in line.split());decoded[fields['video']]=fields
    rows={}
    for label,name in [(n,n) for n in VIDEO_FILES]+[('remux:avc.mp4','clip-avc.mp4')]:
        row=decoded.get(label);ref=MEDIA_REFERENCE[name]
        require(row,'video: %s was not decoded: %r'%(label,text))
        require(row['codec']==VIDEO_FILES[name]==ref['decoder'] and row['mime']==ref['mime'],'video: %s went through %s (%s)'%(label,row['codec'],row['mime']))
        for key in ('width','height','frames','first_us','last_us','buffer_bytes','image_bytes'):
            require(int(row[key])==ref[key],'video: %s %s=%s, reference %s'%(label,key,row[key],ref[key]))
        for key in ('buffer_sha256','image_sha256'):
            require(row[key]==ref[key],'video: %s %s differs from the Linux reference: %s vs %s'%(label,key,row[key],ref[key]))
        # Presentation times: the clip's own; for the app's remux, the times
        # the Linux build of the same MPEG4Writer stored in its remux (it
        # rounds them to its timescale), decoded by the Linux job.
        times=MEDIA_REMUX_DECODE['avc.mp4']['times_sha256'] if label=='remux:avc.mp4' else ref['times_sha256']
        require(row['times_sha256']==times,'video: %s times_sha256 differs from the Linux reference: %s vs %s'%(label,row['times_sha256'],times))
        require(row['ordered']=='1' and ref['ordered'],'video: %s pictures not in presentation order'%label)
        require(ref.get('ffmpeg_image_sha256')==ref['image_sha256'],'video: %s reference not checked against FFmpeg'%name)
        # The output format: raw video, flexible YUV 4:2:0, the clip's size, a stride and the crop rectangle.
        require(row['format'].startswith('video/raw/%d/%dx%d/stride='%(0x7F420888,ref['width'],ref['height'])) and
                row['format'].endswith('/crop=0,0,%d,%d'%(ref['width']-1,ref['height']-1)),'video: %s output format %r'%(label,row['format']))
        rows[label]={'codec':row['codec'],'frames':int(row['frames']),'image_sha256':row['image_sha256'],'buffer_sha256':row['buffer_sha256'],'bit_exact':True}
    muxed={}
    for line in lines[1:]:
        if line.startswith('remux='):
            fields=dict(x.split('=',1) for x in line.split());muxed[fields.pop('remux')]=fields
    require(sorted(muxed)==sorted(MEDIA_REMUX)==['avc.mp4','vp9.webm'],'video: MediaMuxer results %r'%sorted(muxed))
    for label,fields in muxed.items():
        ref=MEDIA_REMUX[label]
        require(fields['same_data']=='1' and fields==ref,'video: MediaMuxer %s differs from the Linux reference: %r vs %r'%(label,fields,ref))
        require(0<=int(fields['max_time_delta_us'])<=1000,'video: MediaMuxer %s moved sample times by %s us'%(label,fields['max_time_delta_us']))
    return {'codecs':sorted(listed),'clips':rows,'remux':muxed}
def expected_encoders():
    """The encoders of this machine: AAC is built in; H.264 is Windows' own
    (Media Foundation), listed exactly where Windows has it. The runners have
    no graphics card, whose encoder would be listed without the file too.
    Android lists a codec's old name (Android 9's OMX.google.) as well."""
    windows=(Path(os.environ.get('SystemRoot','C:/Windows'))/'System32/mfh264enc.dll').is_file()
    return {'c2.android.aac.encoder':'audio/mp4a-latm','OMX.google.aac.encoder':'audio/mp4a-latm',**({'c2.androdos.avc.encoder':'video/avc'} if windows else {})}
def media_check(text,audio_lines):
    """The app's media.txt (MediaProbe.java) against the Linux reference, and
    the host audio server's report of the decoded stream the app played."""
    require(text and not text.startswith('error='),'media: the app failed: %r'%text)
    lines=text.strip().split('\n')
    codecs=lines[0]
    require(codecs.startswith('codecs='),'media: no codec list: %r'%codecs)
    listed={}
    for entry in codecs[len('codecs='):].split(','):
        parts=entry.split(':');listed[parts[0]]=parts[1:]
    encoders={name:listed.pop(name) for name,parts in list(listed.items()) if 'encoder' in parts}
    require({name:parts[0].split('/')[:2] for name,parts in encoders.items()}=={n:t.split('/') for n,t in expected_encoders().items()} and
            all(('software' in parts)==(parts[0].startswith('audio/')) for name,parts in encoders.items()),'media: MediaCodecList reports the encoders %r'%encoders)
    # Exactly the linked decoders, each software-only with its one media type
    # (milestone 3 adds the video decoders: their capabilities are checked by
    # video_check; here only their media type, software-only, no encoder).
    require(sorted(listed)==sorted({**MEDIA_DECODERS,**VIDEO_DECODERS}),'media: MediaCodecList reports %r'%sorted(listed))
    for name,parts in listed.items():
        if name in VIDEO_DECODERS:
            require(parts[0]==VIDEO_DECODERS[name] and parts[-1]=='software' and 'encoder' not in parts,'media: %s listed as %r'%(name,parts))
            continue
        # TYPE/MAX_INPUT_CHANNELS: the media type itself contains a slash.
        media_type,_,max_channels=parts[0].rpartition('/')
        require(media_type==MEDIA_DECODERS[name] and max_channels.isdigit() and int(max_channels)>=2 and parts[-1]=='software' and 'encoder' not in parts,
            'media: %s listed as %r'%(name,parts))
    decoded={}
    for line in lines[1:]:
        if not line.startswith('file='):continue
        fields=dict(x.split('=',1) for x in line.split())
        decoded[fields['file']]=fields
    rows={}
    for name,decoder in MEDIA_FILES.items():
        for label in [name]+(['fd-async:'+name] if name=='tone-aac.m4a' else []):
            row=decoded.get(label);ref=MEDIA_REFERENCE[name]
            require(row,'media: %s was not decoded: %r'%(label,text))
            require(row['codec']==decoder and row['mime']==ref['mime'],'media: %s went through %s (%s)'%(label,row['codec'],row['mime']))
            require(int(row['bytes'])==ref['bytes'] and row['sha256']==ref['sha256'],
                'media: %s PCM differs from the Linux reference: %s bytes %s vs %d %s'%(label,row['bytes'],row['sha256'],ref['bytes'],ref['sha256']))
            require(row['channels']=='2' and row['encoding']=='2' and int(row['rate']) in (44100,48000),'media: %s output format %r'%(label,row))
            rows[label]={'codec':row['codec'],'bytes':int(row['bytes']),'sha256':row['sha256'],'rate':int(row['rate']),'bit_exact':True}
    played=[l for l in lines if l.startswith('played=')]
    aac=MEDIA_REFERENCE['tone-aac.m4a'];frames=aac['bytes']//4
    require(played==['played=tone-aac.m4a frames=%d rate=48000 channels=2'%frames],'media: playback result %r'%played)
    track='ANDRODOS_AUDIO_TRACK id=3 rate=48000 channels=2 format=0x1 mode=stream frames=%d sha256=%s '%(frames,aac['sha256'])
    require(any(l.startswith(track) for l in audio_lines),'media: the audio server did not receive the decoded AAC exactly: %r'%audio_lines)
    # SoundPool (frameworks/base media/jni/soundpool over libmediandk and the
    # host AudioTrack): the Vorbis sound loaded through a file descriptor,
    # decoded natively, and played once as a static track; the audio server
    # must have received exactly the reference PCM, all of it.
    vorbis=MEDIA_REFERENCE['tone-vorbis.ogg'];sound_frames=vorbis['bytes']//4
    pooled=[l for l in lines if l.startswith('soundpool=')]
    require(len(pooled)==1 and re.fullmatch(r'soundpool=tone-vorbis\.ogg sample=[1-9][0-9]* status=0 stream=[1-9][0-9]*',pooled[0]),'media: SoundPool result %r'%pooled)
    sound_track=re.compile(r'ANDRODOS_AUDIO_TRACK id=([0-9]+) rate=44100 channels=2 format=0x1 mode=static frames=%d sha256=%s '%(sound_frames,vorbis['sha256']))
    sound_ids=[int(m.group(1)) for m in map(sound_track.match,audio_lines) if m]
    require(len(sound_ids)==1 and sound_ids[0]>3,'media: the audio server did not receive the SoundPool sound exactly: %r'%audio_lines)
    return {'codecs':sorted(listed),'files':rows,'played_frames':frames,
            'soundpool':{'file':'tone-vorbis.ogg','track':sound_ids[0],'frames':sound_frames,'sha256':vorbis['sha256'],'bit_exact':True}}
def product_run(engine,runtime,apk,framework,out,variant=None,gpu_built=True):
    """A3 product run: run-app runs the signed fixture APK interactively in its
    own persistent AppContainer profile and data directory. Three separate
    engine processes, each driven by this process as a user: click the button
    (the app saves its count to SharedPreferences and a private file) and close
    the window. Run 2 must start showing the saved count and save count+1; run
    3 starts after the profile registration was deleted (all that remains is
    the data on disk and the name the SID is derived from, as after a Windows
    restart) and must do the same with count+2.

    A5 milestone 3 (art/framework/GPU-HOST.md): the default runs (ANDRODOS_GPU
    unset, automatic selection) must select CPU drawing for want of a hardware
    adapter and draw every frame in software. The same three runs, with every
    check, are repeated for two test-only faults:
      variant self-check-fail: automatic selection with the GPU self-check
        made to fail (WARP standing in for the missing hardware adapter):
        CPU drawing must be selected because of the mismatch;
      variant device-lost: ANDRODOS_GPU=warp and both GL contexts (HWUI's and
        the presenter's) lost at HWUI's second swap: the app must go on
        drawing in software and pass every check."""
    app_id='com.androdos.resourcefixture';profile='AndroDos.App.'+app_id
    require(variant in (None,'self-check-fail','device-lost'),'Unknown product run variant')
    prefix='product-run' if not variant else 'product-run-'+variant
    # After a device loss the compositor paints every window with GDI, as on
    # the CPU path: the device-lost runs are read back through GDI's print
    # path too (PrintWindow without PW_RENDERFULLCONTENT), which paints nothing
    # for a window still on its GPU swap chain.
    composed=False
    root=Path(tempfile.gettempdir())/('AndroDos product שלום'+('' if not variant else ' '+variant));remove_data(root)
    delete_app_profile(profile)
    # The app's data directory: /data/user/0/<id> in the app (guest paths).
    files=root/app_id/'first/user/0'/app_id/'files';ui=ProductRunUser();runs=[]
    try:
        for number in [1,2,3]:
            if number==3:require(delete_app_profile(profile)==0,'Cannot delete the app profile registration')
            # Run 3 finds the shared runtime changed (one byte, with the old size and time).
            changed_copy=number==3
            if changed_copy:
                shared=next((root/'.runtime').glob('*/runtime/boot/core-libart.jar'));kept=shared.stat()
                with open(shared,'r+b') as f:f.seek(kept.st_size//2);byte=f.read(1);f.seek(kept.st_size//2);f.write(bytes([byte[0]^1]))
                os.utime(shared,ns=(kept.st_atime_ns,kept.st_mtime_ns))
            # A7: run 1 has no network access (no internetClient capability);
            # runs 2 and 3 are granted it (--internet). The app records what
            # its own network check got in network.txt.
            internet=number>1;network=files/'network.txt'
            keystore=files/'keystore.txt';jit_result=files/'jit.txt'
            for stale in [jit_result,network,files/'connectivity.txt',files/'paths.txt',files/'network-progress.txt',files/'native.txt',files/'native-cpp.txt',files/'native-math.txt',files/'native-zlib.txt',files/'native-libc.txt',files/'native-libc-full.txt',files/'native-sys.txt',files/'native-sys-full.txt',files/'native-net.txt',files/'native-tls.txt',files/'hostenv.txt',files/'alarm.txt',files/'rendernode.txt',files/'service.txt',keystore,files/'keystore-progress.txt',files/'audio.txt',files/'media.txt',files/'video.txt']:
                if stale.exists():stale.unlink()
            started=time.time()
            # The fixture's runs keep JNI checking on (CheckJNI caught the
            # ELF JNI ABI bug); real-app runs measure the product mode.
            # A4: the fixture's native code runs over the original bionic libc.so in every
            # run (main() sets ANDRODOS_BIONIC_LIBC=original for this whole qualification;
            # real apps keep the hand-written subset, app-windows-run.py).
            # The fixture's checks expect a Hebrew Windows (its he-IL strings, right-to-left):
            # the Windows display languages are stated for the run (HostLocaleManager).
            env=dict(os.environ,ANDRODOS_CHECK_JNI='1',ANDRODOS_APP_DESTROY_VM='1',ANDRODOS_JIT_CODE_DUMP='1',ANDRODOS_BIONIC_LIBC='original',ANDRODOS_UI_LANGUAGES='he-IL;en-US')
            for name in ('ANDRODOS_GPU','ANDRODOS_GPU_TEST'):env.pop(name,None)
            if variant=='self-check-fail':env['ANDRODOS_GPU_TEST']='self-check-fail'
            if variant=='device-lost':env.update(ANDRODOS_GPU='warp',ANDRODOS_GPU_TEST='device-lost')
            proc=subprocess.Popen([str(engine),'run-app',str(runtime),str(apk),str(framework),sha(framework),str(root),app_id]+(['--internet'] if internet else []),
                stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,encoding='utf-8',errors='replace',env=env)
            output={}
            readers=[threading.Thread(target=lambda key,stream:output.__setitem__(key,stream.read()),args=(key,stream),daemon=True) for key,stream in [('stdout',proc.stdout),('stderr',proc.stderr)]]
            for reader in readers:reader.start()
            record={'run':number};failure=None
            try:
                h=ui.window(240);require(h,'run %d: no app window'%number)
                record['window_seconds']=round(time.time()-started,1)
                time.sleep(3);record['window_size']=list(ui.size(h))
                # The window as the desktop shows it: title, icons, taskbar identity, monitor DPI.
                identity=window_identity(h)
                record['window_identity']={'title':identity['title'],'app_user_model_id':identity['app_user_model_id'],'monitor_dpi':identity['monitor_dpi'],
                    'icon_big':identity['icon_big'] and identity['icon_big']['size'],'icon_small':identity['icon_small'] and identity['icon_small']['size'],
                    'icon_big_problems':icon_checks(identity['icon_big'],FIXTURE_ICON_BACKGROUND,FIXTURE_ICON_FOREGROUND),
                    'icon_small_problems':icon_checks(identity['icon_small'],FIXTURE_ICON_BACKGROUND,FIXTURE_ICON_FOREGROUND)}
                if variant=='device-lost':
                    # The loss comes at HWUI's second frame: wait until GDI paints the window.
                    deadline=time.time()+15
                    while time.time()<deadline and len({b for b in ui.capture(h)[54::97]})<3:time.sleep(0.5)
                first=ui.capture(h,composed);(out/('%s-%d-start.bmp'%(prefix,number))).write_bytes(first);record['start_bmp']=hashlib.sha256(first).hexdigest()
                ui.click(h,640,43)
                end=time.time()+60
                while time.time()<end and not ((files/'clicks.txt').exists() and (files/'clicks.txt').read_text(errors='replace')=='clicks=%d'%number):time.sleep(0.25)
                record['saved']=(files/'clicks.txt').read_text(errors='replace') if (files/'clicks.txt').exists() else None
                # The redraw after the click: up to 10 s for the window to show it.
                time.sleep(1);after=ui.capture(h,composed);deadline=time.time()+10
                while after==first and time.time()<deadline:time.sleep(0.5);after=ui.capture(h,composed)
                (out/('%s-%d-after-click.bmp'%(prefix,number))).write_bytes(after);record['after_click_bmp']=hashlib.sha256(after).hexdigest()
                end=time.time()+90
                while time.time()<end and not network.exists():time.sleep(0.5)
                time.sleep(0.5);record['network']=network.read_text(encoding='utf-8',errors='replace') if network.exists() else None
                told=files/'connectivity.txt';record['connectivity']=told.read_text(encoding='utf-8',errors='replace') if told.exists() else None
                # AndroidKeyStore (keystore.txt): written once all its checks ran.
                end=time.time()+90
                while time.time()<end and not keystore.exists():time.sleep(0.5)
                time.sleep(0.5)
                # Audio (audio.txt): written after both tracks were released.
                end=time.time()+60
                while time.time()<end and not (files/'audio.txt').exists():time.sleep(0.5)
                time.sleep(0.5)
                # Media (media.txt): written after the decodes and the playback.
                if MEDIA_REFERENCE:
                    end=time.time()+120
                    while time.time()<end and not (files/'media.txt').exists():time.sleep(0.5)
                    time.sleep(1)
                    # Video (video.txt, milestone 3): written after the clips and the remuxes.
                    end=time.time()+240
                    while time.time()<end and not (files/'video.txt').exists():time.sleep(0.5)
                    time.sleep(1)
                # The C library suite (native-libc.txt), then the native-gaps suite
                # (native-sys.txt) and the native network check (native-net.txt): the last.
                end=time.time()+120
                while time.time()<end and not (files/'native-libc.txt').exists():time.sleep(0.5)
                end=time.time()+180
                while time.time()<end and not (files/'native-tls.txt').exists():time.sleep(0.5)
                time.sleep(0.5)
                # What the app can learn about its host (hostenv.txt, HostEnvProbe.java).
                end=time.time()+120
                while time.time()<end and not (files/'hostenv.txt').exists():time.sleep(0.5)
                time.sleep(0.5)
                ui.close(h);proc.wait(timeout=180)
            except Exception as error:
                # Keep what the engine reported (exit status, log) for the
                # failure, not only the driver's exception.
                failure=error;time.sleep(2)
            finally:
                if proc.poll() is None:proc.kill();proc.wait()
                for reader in readers:reader.join(30)
            record['exit']=proc.returncode
            # A4 (art/windows/NDK-HOST.md): the fixture's NDK library, loaded
            # by System.loadLibrary, ran two pthreads over mmap regions and
            # files in the app's files directory: the exact result is required.
            native_result=files/'native.txt';record['native']=native_result.read_text(encoding='utf-8',errors='replace') if native_result.exists() else None
            # The C++ library over libc++_shared.so (std::thread/mutex, a C++
            # exception with a Hebrew message, string streams): required.
            cpp_result=files/'native-cpp.txt';record['native_cpp']=cpp_result.read_text(encoding='utf-8',errors='replace') if cpp_result.exists() else None
            # The fixture's service: bound, started, stopSelf while bound, unbound, destroyed.
            service_result=files/'service.txt';record['service']=service_result.read_text(encoding='utf-8',errors='replace') if service_result.exists() else None
            # Alarm -> pending intent -> broadcast to a run-time receiver.
            alarm_result=files/'alarm.txt';record['alarm']=alarm_result.read_text(encoding='utf-8',errors='replace') if alarm_result.exists() else None
            # RenderNode recording through the original RecordingCanvas JNI and
            # the software drawing Compose uses for it (RenderNodeProbe.java).
            render_node_result=files/'rendernode.txt';record['render_node']=render_node_result.read_text(encoding='utf-8',errors='replace') if render_node_result.exists() else None
            # The C math library: the original bionic libm.so, exact bits.
            math_result=files/'native-math.txt';record['native_math']=math_result.read_text(encoding='utf-8',errors='replace') if math_result.exists() else None
            # zlib: Android's original libz.so, exact results.
            zlib_result=files/'native-zlib.txt';record['native_zlib']=zlib_result.read_text(encoding='utf-8',errors='replace') if zlib_result.exists() else None
            # The C library suite over the original libc.so (and its full text, for a difference).
            libc_result=files/'native-libc.txt';record['native_libc']=libc_result.read_text(encoding='utf-8',errors='replace') if libc_result.exists() else None
            libc_full=files/'native-libc-full.txt'
            if libc_full.exists():shutil.copyfile(libc_full,out/('%s-%d-native-libc-full.txt'%(prefix,number)))
            # The native-gaps suite (and its full text) and the native network check.
            sys_result=files/'native-sys.txt';record['native_sys']=sys_result.read_text(encoding='utf-8',errors='replace') if sys_result.exists() else None
            sys_full=files/'native-sys-full.txt'
            if sys_full.exists():shutil.copyfile(sys_full,out/('%s-%d-native-sys-full.txt'%(prefix,number)))
            net_result=files/'native-net.txt';record['native_net']=net_result.read_text(encoding='utf-8',errors='replace') if net_result.exists() else None
            tls_result=files/'native-tls.txt';record['native_tls']=tls_result.read_text(encoding='utf-8',errors='replace') if tls_result.exists() else None
            hostenv_result=files/'hostenv.txt';hostenv=hostenv_result.read_text(encoding='utf-8',errors='replace') if hostenv_result.exists() else None
            record['hostenv']=None if hostenv is None else '%s-%d-hostenv.txt'%(prefix,number)
            if hostenv is not None:(out/record['hostenv']).write_text(hostenv,encoding='utf-8')
            progress=files/'network-progress.txt';record['network_progress']=progress.read_text(encoding='utf-8',errors='replace') if progress.exists() else None
            # AndroidKeyStore through the original provider and the host keystore.
            record['keystore']=keystore.read_text(encoding='utf-8',errors='replace') if keystore.exists() else None
            keystore_progress=files/'keystore-progress.txt';record['keystore_progress']=keystore_progress.read_text(encoding='utf-8',errors='replace') if keystore_progress.exists() else None
            # AudioTrack through the original JNI to the host audio server (MEDIA-HOST.md).
            audio_result=files/'audio.txt';record['audio']=audio_result.read_text(encoding='utf-8',errors='replace') if audio_result.exists() else None
            # MediaExtractor + MediaCodec over the original Codec2 decoders (MEDIA-HOST.md, milestone 2).
            media_result=files/'media.txt';record['media']=media_result.read_text(encoding='utf-8',errors='replace') if media_result.exists() else None
            # Video decoding and MediaMuxer (MEDIA-HOST.md, milestone 3).
            video_result=files/'video.txt';record['video']=video_result.read_text(encoding='utf-8',errors='replace') if video_result.exists() else None
            stderr=output.get('stderr','');(out/('%s-%d.stderr.log'%(prefix,number))).write_text(stderr,encoding='utf-8')
            record['audio_lines']=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_AUDIO_')]
            if failure:
                record['failure']=str(failure);record['stdout']=output.get('stdout','')[-4000:];record['stderr_tail']=stderr[-6000:]
                print(json.dumps({'product_run':record},ensure_ascii=False),flush=True)
                raise RuntimeError('run %d: %s (engine exit %s)'%(number,failure,proc.returncode))
            record['lines']=[l for l in stderr.splitlines() if l.startswith(('ANDRODOS_APP','ANDRODOS_ACTIVITY_STAGE','ANDRODOS_FRAMEWORK_STAGE'))]
            # A4 original libc: the selection, the system call layer's log (calls it does not
            # implement, options it refuses) and the %fs safety net (must never fire).
            record['bionic_lines']=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_BIONIC')]
            # A6 M-b: the compiled boot image the engine verified and staged, and the VM used.
            record['boot_image_lines']=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_BOOT_IMAGE')]
            # A6 M-c: ART's JIT in this run (its report, the app's compiled methods, the code gate).
            record['jit']=jit_record(stderr,root/app_id/'first',out,'%s-%d'%(prefix,number))
            # The fixture's own hot method (JitProbe.mix): its exact result, whichever code ran.
            record['jit_probe']=jit_result.read_text(encoding='utf-8',errors='replace') if jit_result.exists() else None
            proof=json.loads(output.get('stdout','') or 'null');record['proof']=proof;runs.append(record)
            # Resources (measurement, A6): the app process's peak memory and
            # CPU time from its job, the run's length, the time to the window.
            if proof:record['resources']={'peak_memory_mb':round(proof.get('peak_memory_bytes',0)/1048576,1),'peak_working_set_mb':round(proof.get('peak_working_set_bytes',0)/1048576,1),'cpu_ms':proof.get('cpu_user_ms',0)+proof.get('cpu_kernel_ms',0),
                'wall_ms':proof.get('wall_ms'),'window_seconds':record.get('window_seconds')}
            # A5 milestone 3: the renderer this run selected and what drew its frames.
            record['gpu']={'selection':gpu_selections(stderr),'frame_stats':frame_stats(stderr),
                'lines':[l for l in stderr.splitlines() if l.startswith(('ANDRODOS_GPU_TEST','ANDRODOS_GPU_LOST','ANDRODOS_GPU_PRESENTER_LOST','ANDRODOS_GPU_COMPARE','ANDRODOS_GPU_HWUI=','ANDRODOS_APP_END'))]}
            record['variant']=variant
            print(json.dumps({'product_run':record},ensure_ascii=False),flush=True)
            require(proc.returncode==0 and proof and proof['passed'] is True and proof['app_ran_and_closed'] is True,'run %d failed'%number)
            what='%s %d'%(prefix,number)
            # The fixture uses no WebView: its job keeps one process (WEBVIEW-HOST.md).
            record['webview_job']=require_one_process_job(proof,what)
            if variant is None:
                if gpu_built:require_cpu_fallback(stderr,what)
                else:require(require_single_selection(stderr,what)["reason"]=="no-gpu-build",what+": not on the CPU")
                require_software_frames(stderr,what)
            elif variant=='self-check-fail':
                # The self-check ran on the candidate (its comparison line) and
                # failed; automatic selection then drew on the CPU, and nothing
                # else of the GPU path ran.
                s=require_single_selection(stderr,what)
                require(s['select']=='cpu' and s['reason']=='self-check-mismatch' and s['test']=='self-check-fail'
                    and s['adapter'].startswith(WARP_ADAPTER) and s['adapter'].endswith(' (test candidate)'),'%s: the failed self-check did not select the CPU: %s'%(what,s['line']))
                compare=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_GPU_COMPARE=')]
                require(len(compare)==1 and ' interiors=0 ' in compare[0],'%s: the self-check comparison did not run or did not fail: %r'%(what,compare))
                require('ANDRODOS_FRAMEWORK_GPU=' not in stderr,'%s: the failed self-check was reported as passed'%what)
                allowed=('ANDRODOS_GPU_SELECT=','ANDRODOS_GPU_EGL=','ANDRODOS_GPU_ADAPTER=','ANDRODOS_GPU_RENDERER=','ANDRODOS_GPU_GL=','ANDRODOS_GPU_COMPARE=')
                other=[l for l in stderr.splitlines() if l.startswith('ANDRODOS_GPU') and not l.startswith(allowed)]
                require(not other,'%s: GPU drawing started after the failed self-check: %r'%(what,other[:5]))
                require_software_frames(stderr,what)
            else:
                # Both contexts lost (ANGLE's GL_CHROMIUM_lose_context), found by
                # the GL reset status, reported once; the activity host switched
                # every window to software and the presenter released its swap
                # chains; frames before the loss by HWUI, after it by software.
                s=require_single_selection(stderr,what)
                require(s['select']=='warp' and s['reason']=='forced' and s['adapter'].startswith(WARP_ADAPTER),'%s: %s'%(what,s['line']))
                require('ANDRODOS_GPU_HWUI=installed' in stderr and 'ANDRODOS_GPU_TEST_LOSE=hwui context-lost' in stderr and 'ANDRODOS_GPU_TEST_LOSE=presenter context-lost' in stderr,
                    '%s: the contexts were not lost as the test asked'%what)
                # (Each of these lines is one write; another thread's line may still
                # have been split around it, so it is found anywhere in a line.)
                marked=lambda key:[l[l.index(key):] for l in stderr.splitlines() if key in l]
                lost=marked('ANDRODOS_GPU_LOST ')
                require(len(lost)==1 and lost[0].startswith('ANDRODOS_GPU_LOST source=hwui signal=reset-status action=cpu-drawing'),'%s: device loss not found by the reset status: %r'%(what,lost))
                require('ANDRODOS_GPU_LOST_FALLBACK=software-requested' in stderr and 'ANDRODOS_GPU_LOST_JAVA=renderer-disabled' in stderr,'%s: the activity host was not told'%what)
                switched=marked('ANDRODOS_GPU_LOST_SOFTWARE=')
                require(len(switched)==1 and switched[0].startswith('ANDRODOS_GPU_LOST_SOFTWARE=windows=') and int(switched[0].rsplit('=',1)[1])>=1,'%s: windows not switched to software: %r'%(what,switched))
                require(marked('ANDRODOS_GPU_PRESENTER_LOST=windows-released '),'%s: the presenter kept its swap chains'%what)
                require('ANDRODOS_APP_END=gpu-lost' not in stderr,'%s: the app ended instead of drawing in software'%what)
                stats=frame_stats(stderr)
                require(stats and stats['hwui']>=1 and stats['software']>=1 and stats['renderer']=='hwui' and stats['presenter']=='lost-gdi',
                    '%s: frames after the loss not drawn in software: %r'%(what,stats))
            # With a boot image in the runtime, the run must have staged and used it.
            if (Path(runtime)/'boot/boot-image.sha256').is_file():
                require(proof.get('boot_image') is True and any(l.startswith('ANDRODOS_BOOT_IMAGE loaded=1 ') for l in record['boot_image_lines']),
                    'run %d: the compiled boot image was not used: %r'%(number,record['boot_image_lines']))
                # With the image, ART's JIT compiled code in this run and that code
                # passed the TEB-slot gate (A6 M-c).
                require(record['jit']['passed'],'run %d: no JIT compilation or the JIT code gate failed: %r'%(number,{k:record['jit'].get(k) for k in ('lines','gate')}))
                # The app's own hot method runs as JIT code (its entry point is in the
                # code cache) and computed the exact result.
                require(record['jit_probe']=='jit=e92cdda0' and 'int com.androdos.resourcefixture.JitProbe.mix(int, int)' in record['jit']['app_method_sample'],
                    'run %d: the fixture\'s hot method did not run as JIT code: %r %r'%(number,record['jit_probe'],record['jit']['app_method_sample'][:20]))
            # The fixture leaves no thread behind: the VM is destroyed, so a
            # thread the host leaks still fails here.
            # (With HWUI installed its RenderThread stays, as in milestone 2.)
            require(proof['vm_destroyed'] is True and proof.get('threads_left')==0 and proof.get('renderer_threads')==(1 if variant=='device-lost' else 0),'run %d: threads left or VM not destroyed'%number)
            # Broadcasts reach run-time receivers through the app thread, and
            # the fixture unregisters its receiver: neither error may return.
            for bad in ('performReceive raw','IntentReceiverLeaked'):
                require(bad not in stderr,'run %d: %s in the app log'%(number,bad))
            require('ANDRODOS_CLOCKS ' in stderr and 'ANDRODOS_FIRST_FRAME ' in stderr,'run %d: missing clock check or first-frame time'%number)
            require(proof['appcontainer']==1 and proof['host_read']==-5 and proof['profile']==profile,'run %d isolation failed'%number)
            require(record['saved']=='clicks=%d'%number,'run %d: the app did not save count %d'%(number,number))
            require(proof['data_existing'] is (number>1) and proof['profile_created'] is (number!=2),'run %d: unexpected profile/data state'%number)
            require(proof.get('internet_capability') is internet,'run %d: unexpected network capability'%number)
            paths=files/'paths.txt';record['paths']=paths.read_text(encoding='utf-8',errors='replace') if paths.exists() else None
            # One copy of the runtime for every app of the data folder, made by the first run and used by the
            # next ones; a changed file in it is found and the copy made again (run 3, changed_copy above).
            record.update(start_record(stderr));copy=record['runtime_copy'] or {}
            require(proof.get('runtime_shared') is True and copy.get('shared')==1,'run %d did not use the shared runtime: %r'%(number,copy))
            require(copy.get('made')==(1 if number==1 or changed_copy else 0) and copy.get('replaced')==('changed file core-libart.jar' if changed_copy else None),
                'run %d: the shared runtime was not used, or not made again, as expected: %r'%(number,copy))
            require((record['start_times'] or {}).get('first_frame_at_ms',-1)>0,'run %d: no start times: %r'%(number,record['start_times']))
            require(not (root/app_id/'runtime').exists() and len(list((root/'.runtime').iterdir()))==1,'run %d left more than one runtime copy'%number)
            record['runtime_directory']=str(next((root/'.runtime').glob('*/runtime')));record['short_name_spelling']='~' in str(root)
            # Guest paths: the app's own paths and every log line are free of
            # the user's profile and the host data root (ACTIVITY-HOST.md).
            record['app_paths']=require_guest_paths(stderr,'run %d'%number,host_private_strings(root),app_id)
            # The host environment (art/windows/java/guest_environment.cpp, guest_system_mount.hpp):
            # the app's Java and native environment, properties, working directory, identity,
            # canonical paths and 8.3 short names name no host value and never leave the guest
            # file system; the environment is an Android 16 app process's.
            record['host_environment']=require_host_environment(hostenv,'run %d'%number,host_identity_strings(root,runtime,Path(engine).parent),app_id)
            record['app_environment']=require_guest_environment_line(stderr,'run %d'%number,app_id)
            record['fidelity']=require_fidelity(record,stderr,hostenv,'run %d'%number,app_id)
            require(record['native_cpp']=='sorted=19 total=60 caught=\u05e9\u05dc\u05d5\u05dd',
                'run %d: the app\'s C++ library did not run as built: %r'%(number,record['native_cpp']))
            require(record['service']=='create=1 start=1 startId=1 stopSelf=true bind=1 unbind=1 destroy=1 main=true','run %d: the service lifecycle differs: %r'%(number,record['service']))
            require(record['render_node']=='recorded=true rerecorded=true nested=true software-refused=yes pixels=64+960 discarded=true',
                'run %d: RenderNode recording differs: %r'%(number,record['render_node']))
            require(record['alarm']=='alarm=true main=true same=true creator=true','run %d: the alarm did not reach the app\'s receiver: %r'%(number,record['alarm']))
            # AndroidKeyStore (art/framework/KEYSTORE-HOST.md): run 1 generates
            # an AES-GCM key and an EC P-256 key pair and seals a text with
            # them; runs 2 and 3 (the latter after the restart simulation) must
            # find the same keys and open run 1's ciphertext and signature.
            # Every run checks the refusals (sign with an encrypt-only key, a
            # changed GCM tag, a caller IV, keys needing user authentication),
            # KeyInfo (software, never secure hardware), the self-signed
            # certificate, HMAC, AES-CBC/CTR, RSA (PKCS#1, PSS, OAEP) and ECDH.
            expected_keystore=('aes=ok ec=ok aliases=2 persisted=%s sign-refused=ok bad-tag=ok caller-iv-refused=ok auth-refused=ok '
                'keyinfo=ok cert=ok hmac=ok aes-cbc=ok aes-ctr=ok rsa=ok ecdh=ok')%('true' if number>1 else 'false')
            record['keystore_files']=keystore_files(root/app_id/'first/misc/keystore',app_id)
            require(record['keystore']==expected_keystore,'run %d: AndroidKeyStore result differs: %r (progress %r)'%(number,record['keystore'],record['keystore_progress']))
            require(record['keystore_files']['master_dpapi'] and record['keystore_files']['keys_sealed'],'run %d: keystore files not protected as required: %r'%(number,record['keystore_files']))
            # Audio (art/framework/MEDIA-HOST.md): the app writes a known tone
            # through android.media.AudioTrack (original Java and JNI); the host
            # audio server must have consumed exactly those bytes and the
            # renderer (WASAPI, or the capture sink where Windows has no audio
            # endpoint) received them unchanged; position, marker and periodic
            # callbacks, states, focus and volume behave as on Android.
            require(record['audio']==expected_audio_line(),'run %d: AudioTrack result differs: %r'%(number,record['audio']))
            record['audio_check']=audio_host_check(record['audio_lines'])
            # Compressed audio (MEDIA-HOST.md, milestone 2): every test sound
            # through MediaExtractor and MediaCodec (synchronous; the AAC also
            # from a file descriptor with an asynchronous codec) gives the PCM
            # of the same original decoders built for Linux, bit for bit; the
            # decoders listed are exactly the linked ones; the decoded AAC
            # played through AudioTrack reaches the audio server unchanged.
            if MEDIA_REFERENCE:record['media_check']=media_check(record['media'],record['audio_lines'])
            # Video (milestone 3): every clip decoded to byte buffers gives the
            # Linux reference's pictures (FFmpeg's too) and buffers; the video
            # decoders listed are exactly the linked ones; MediaMuxer keeps
            # every sample.
            if MEDIA_REFERENCE:record['video_check']=video_check(record['video'])
            require(record['native_math']==FIXTURE_MATH,'run %d: libm results differ from Google\'s libm.so: %r'%(number,record['native_math']))
            libm=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_NATIVE loaded libm.so ')]
            require(libm and all(' stubbed=0' in l for l in libm),'run %d: the original libm.so was not loaded cleanly: %r'%(number,libm))
            require(record['native_zlib']==FIXTURE_ZLIB,'run %d: zlib results differ from Google\'s libz.so: %r'%(number,record['native_zlib']))
            libz=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_NATIVE loaded libz.so ')]
            require(libz and all(' stubbed=0' in l for l in libz),'run %d: the original libz.so was not loaded cleanly: %r'%(number,libz))
            require(record['native']=='threads=2 files=2 sum0=8355840 sum1=8355840 exit=7 dtor=5 self=1',
                'run %d: the app\'s NDK library did not run as built: %r'%(number,record['native']))
            # A4 original libc (art/windows/NDK-HOST.md): explicit selection, libc.so loaded with
            # every %fs access and syscall rewritten, every library bound with no stub, the
            # safety net never used, and the C library suite equal to Google's libc.so.
            bionic=record['bionic_lines']
            require('ANDRODOS_BIONIC_LIBC=original reason=requested' in bionic,'run %d: the original libc was not selected: %r'%(number,bionic[:5]))
            libc=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_NATIVE loaded libc.so ')]
            require(len(libc)==1 and ' fs_unrewritten=0 ' in libc[0] and ' syscall_traps=0 ' in libc[0] and ' stubbed=0' in libc[0] and ' libc=original ' in libc[0],
                'run %d: libc.so was not loaded with every site rewritten: %r'%(number,libc))
            loaded=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_NATIVE loaded ')]
            require(loaded and all(' libc=original ' in l and ' fs_unrewritten=0 ' in l and ' stubbed=0' in l for l in loaded),'run %d: a library was not loaded cleanly over the original libc: %r'%(number,loaded))
            # Java's Math copy of libm.so (bound to the subset in either mode): once, every %fs
            # access rewritten, nothing stubbed.
            math_libm=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_MATH_LIBM loaded libm.so ')]
            require(len(math_libm)==1 and ' libc=subset ' in math_libm[0] and ' fs_other=0 ' in math_libm[0] and math_libm[0].endswith(' stubbed=0'),
                'run %d: Java\'s Math libm.so was not loaded cleanly: %r'%(number,math_libm))
            # The platform compat config (HostPlatformCompat): bindApplication got PlatformCompat's
            # disabled changes for the fixture's target SDK 35 (the @Disabled ones and those
            # enabled since 36 or later), read from framework.jar's compat config by the original parser.
            compat=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_COMPAT_CONFIG ')]
            fields=dict(item.split('=',1) for item in compat[0].split()[1:] if '=' in item) if len(compat)==1 and ' error=' not in compat[0] else {}
            require(fields.get('target_sdk')=='35' and int(fields.get('files','0'))>=100 and int(fields.get('changes','0'))>=300
                and 0<int(fields.get('disabled','0'))<int(fields.get('changes','0')),'run %d: no platform compat config for the app: %r'%(number,compat))
            require(not [l for l in bionic if l.startswith('ANDRODOS_BIONIC_FS_RESTORE')],'run %d: the %%fs safety net restored the FS base: %r'%(number,[l for l in bionic if 'FS_RESTORE' in l][:5]))
            require(record['native_libc']==FIXTURE_LIBC,'run %d: the C library suite differs from Google\'s libc.so: %r'%(number,record['native_libc']))
            # Native gaps (NDK-HOST.md): sockets over loopback, readiness, record locks, SQLite in
            # WAL mode and signal delivery give Google's libc.so's result under Linux, in every run
            # (with and without the internetClient capability: loopback inside the app's process).
            require(record['native_sys']==FIXTURE_SYS,'run %d: the native-gaps suite differs from Google\'s libc.so: %r'%(number,record['native_sys']))
            # Native name resolution and TCP to Android's connectivity check host: as the Java
            # path, it reaches the host only with the capability; without it the lookup fails
            # (netd's answer to an app without network access: EAI_NODATA, 7).
            if internet:require(record['native_net'] and record['native_net'].startswith('dns=') and ' tcp=HTTP/1.1 204' in record['native_net'],
                'run %d: native code could not reach the network: %r'%(number,record['native_net']))
            else:require(record['native_net']=='dns-error=7','run %d: native code reached the network without the capability: %r'%(number,record['native_net']))
            # ELF TLS in an app library (PT_TLS, a dynamic module of the original libc).
            require(record['native_tls']==FIXTURE_TLS,'run %d: the app library\'s thread-local variables differ: %r'%(number,record['native_tls']))
            tls_loaded=[l for l in record['lines'] if l.startswith('ANDRODOS_APP_NATIVE loaded libfixturetls.so ')]
            require(len(tls_loaded)==1 and ' tls_module=0 ' not in tls_loaded[0],'run %d: libfixturetls.so was not loaded with a TLS module: %r'%(number,tls_loaded))
            require(record['paths']=='existing=/system/etc/fonts.xml missing=/system/etc/androdos-missing/none.txt',
                'run %d: canonical /system paths leaked or changed: %r'%(number,record['paths']))
            # Android's connectivity check host: 204 with no body over plain
            # HTTP (java.net.Socket) and over HTTPS (Conscrypt, Android's CAs).
            # What ConnectivityManager says of that network (ConnectivityProbe.java): connected with the capability, none without it.
            require(record['connectivity']==CONNECTIVITY[internet],'run %d: what the system says of the network: %r'%(number,record['connectivity']))
            if internet:require(record['network'] and record['network'].startswith('dns=') and ' tcp=HTTP/1.1 204' in record['network']
                and ' https=204 body=empty cipher=TLS_' in record['network'],'run %d: the app could not reach the network: %r'%(number,record['network']))
            else:require(record['network'] and 'error=' in record['network'] and ' tcp=' not in record['network'] and ' https=' not in record['network'],
                'run %d: network reached without the capability: %r'%(number,record['network']))
        require(len({r['proof']['profile_sid'] for r in runs})==1,'The app SID changed between runs')
        # The engine's installed size (runtime directory staged for each app).
        runtime_bytes=sum(f.stat().st_size for f in Path(runtime).rglob('*') if f.is_file())
        print(json.dumps({'resources':{'runtime_mb':round(runtime_bytes/1048576,1),'runs':[r.get('resources') for r in runs]}}),flush=True)
        print(json.dumps({'start_times':[r.get('start_times') for r in runs]}),flush=True)
        # Runs 2 and 3 start showing the restored count, so their first frame
        # differs from the first run's (the plain greeting).
        require(runs[1]['start_bmp']!=runs[0]['start_bmp'] and runs[2]['start_bmp']!=runs[0]['start_bmp'],'Restored state not shown')
        require(all(r['after_click_bmp']!=r['start_bmp'] for r in runs),'Click not shown')
        prefs=(root/app_id/'first/user/0'/app_id/'shared_prefs/state.xml').read_text(errors='replace')
        require('name="clicks" value="3"' in prefs,'SharedPreferences file does not hold the count')
        # The app's SQLite database, read independently (Python's own SQLite):
        # one row per click across the three runs, Hebrew labels intact.
        import sqlite3
        with sqlite3.connect('file:'+str(root/app_id/'first/user/0'/app_id/'databases/state.db')+'?mode=ro',uri=True) as connection:
            database=connection.execute('SELECT clicks,label FROM clicks ORDER BY id').fetchall()
        runs.append({'database_rows':database})
        require(database==[(n,'לחיצה %d'%n) for n in [1,2,3]],'SQLite rows not kept across runs: '+repr(database))
        return runs
    finally:
        delete_app_profile(profile);shutil.rmtree(root,ignore_errors=True)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['engine','native-build','framework','fixtures','output']:p.add_argument('--'+n,required=True)
    p.add_argument('--resources-build')
    p.add_argument('--resource-fixture')
    p.add_argument('--bionic',help='bionic-libm-build.py output (original libm.so, compared with Google\'s; bionic-libz-build.py\'s libz.so in its libz/)')
    p.add_argument('--host-build',required=True,help='framework-host-build.py output (AndroDos host services jar)')
    p.add_argument('--angle',help='angle-windows-build.py output (A5 GPU path: libEGL/libGLESv2 from the pinned ANGLE source)')
    p.add_argument('--media-codec',help='media-codec-build.py output for Windows (the decoders outside the app: media-codec-reference.exe)')
    p.add_argument('--media-reference',help='media-codec-build.py output for Linux (reference.json: the PCM of the same decoders built for Linux)')
    p.add_argument('--media-video',help='The video clips of media milestone 3 (media-video-fixture.py --check output of the Linux job)')
    p.add_argument('--webview-provider',help='webview-provider-build.py output: the WebView provider staged in /system (with --webview-bridge)')
    p.add_argument('--webview-bridge',help='webview-bridge-windows-build.py output (AndroDosWebView2.dll)')
    p.add_argument('--gpu-stress',type=int,default=0,help='A5 stability: run the fixture\'s GPU window gate this many more times (with --angle); every run must pass and none may fault')
    p.add_argument('--symbols',nargs='*',default=[],help='native-symbols.json files that name the frames of a native fault (scripts/crash-symbolize.py)')
    a=p.parse_args();require(platform.system()=='Windows' and platform.machine().lower() in ['amd64','x86_64'],'Actual Windows x64 required')
    require(bool(a.webview_provider)==bool(a.webview_bridge),'The WebView provider and its library go together')
    # A4 (art/windows/NDK-HOST.md): with the original bionic staged (--bionic), every run of the
    # fixture in this qualification runs its native code over the original libc.so.
    if a.bionic:os.environ['ANDRODOS_BIONIC_LIBC']='original'
    engine=Path(a.engine).resolve();native=Path(a.native_build).resolve();framework=Path(a.framework).resolve();fixture=Path(a.fixtures).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    result={'passed':False,'component_probe':True,'ui_verified':False,'ordinary_apk_supported':False,'windows':platform.platform(),'cases':[]}
    deferred=[]  # pixel requirements checked after the remaining runs
    def default_cpu(stderr,what,processes=1):
        """A default run (ANDRODOS_GPU unset) with the resource JNI: with the
        GPU profile, automatic selection falls back to the CPU on this GPU-less
        host (require_cpu_fallback); without it, the module draws on the CPU."""
        if a.angle:return require_cpu_fallback(stderr,what,processes)
        s=require_single_selection(stderr,what,processes)
        require(s['select']=='cpu' and s['reason']=='no-gpu-build','%s: %s'%(what,s['line']))
        return s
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
                audit=json.loads((resources/'canvas-jni-audit.json').read_text());require(sha(resources/'canvas-jni-audit.json')==resource_report['canvas_jni_audit_sha256'] and audit['passed'] and audit['native_methods']==canvas_audit.native_methods(result['java_images_requested'],result['java_fonts_requested'],bool(resource_report.get('render_node_requested')),bool(resource_report.get('view_graphics_requested')),bool(resource_report.get('hwui_gpu_requested'))),'Changed or incomplete Canvas native audit')
                result['render_node_jni_audited']=bool(resource_report.get('render_node_requested'))
                require(audit['framework_build_report_sha256']==sha(framework/'report.json'),'Mixed Framework classes and Canvas bridge audit')
            result['native_hwui_raster_requested']=bool(resource_report.get('hwui_inputs'))
            result['gpu_requested']=bool(resource_report.get('gpu_requested'))
            result['native_cpu_raster_requested']=bool(resource_report.get('graphics_inputs'))
            provider=ctypes.WinDLL(str(resource_dll),winmode=0x100|0x800)
            register=provider.AndroDosRegisterFrameworkResources;register.argtypes=[ctypes.c_void_p];register.restype=ctypes.c_int
            check=provider.AndroDosCheckFrameworkResources;check.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_char_p];check.restype=ctypes.c_int
            prepare=provider.AndroDosPrepareFrameworkResources;prepare.argtypes=[ctypes.c_void_p,ctypes.c_char_p];prepare.restype=ctypes.c_int
            require(register(1)==64 and check(1,b'unused',b'unused')==64 and prepare(1,b'unused')==64,'Ordinary-token resource entry admitted JNI')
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
                require(fonts['files']==font_assets(lock),'Changed font-data manifest')
                with zipfile.ZipFile(apk) as archive:
                    for row in fonts['files']:
                        name='assets/'+row['asset'];require(archive.namelist().count(name)==1,'Duplicate/missing font asset');data=archive.read(name);require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed signed font asset')
            if result['system_fonts_requested']:
                require(result['java_fonts_requested'],'System font profile requires checked fonts')
                result['system_font_files']=stage_system_fonts(native/'runtime/system',apk)
                require(a.bionic,'The product run needs the original libm.so and libz.so (--bionic)')
                result['system_bionic']=stage_system_bionic(native/'runtime/system',Path(a.bionic).resolve())
                # A device with WebView: the provider is preinstalled (the fixture does not use it).
                if a.webview_provider:result['webview_provider']=stage_webview_provider(native/'runtime/system',Path(a.webview_provider).resolve(),Path(a.webview_bridge).resolve(),framework)
            result['resource_fixture_report_sha256']=sha(fixture/'report.json')
            if a.media_reference:
                # Media host milestone 2: the Linux reference of every test
                # sound, and the Windows build of the same decoders outside
                # the app must equal it before the app's runs are compared.
                require(a.media_codec,'The media reference check needs the Windows media build')
                reference=Path(a.media_reference).resolve();lock=json.loads((ROOT/'art/framework/media-fixture.lock.json').read_text())
                reference_json=json.loads((reference/'reference.json').read_text())
                MEDIA_REFERENCE.update(reference_json['files']);MEDIA_REMUX.update(reference_json['remux'])
                MEDIA_REMUX_DECODE.update(reference_json['remux_decode']);require('avc.mp4' in MEDIA_REMUX_DECODE,'The Linux reference has no decode of its AVC remux')
                # Milestone 3: the video clips (and the sound of two of them), generated by the Linux job.
                require(a.media_video,'The media reference check needs the video clips (--media-video)')
                video_dir=Path(a.media_video).resolve();video_lock=json.loads((ROOT/'art/framework/media-video-fixture.lock.json').read_text())
                for row in video_lock['files']:
                    clip=video_dir/row['file'];require(clip.is_file() and sha(clip)==row['sha256'],'video: changed clip '+row['file'])
                require(sorted(f.name for f in video_dir.iterdir())==sorted(row['file'] for row in video_lock['files'])==sorted(VIDEO_FILES),'video: unexpected clips')
                require(sorted(MEDIA_REFERENCE)==sorted([row['file'] for row in lock['files']]+list(VIDEO_FILES)+list(VIDEO_SOUNDS)),
                    'media: the reference does not cover the test sounds and clips: %r'%sorted(MEDIA_REFERENCE))
                require(sorted(r for r in MEDIA_REFERENCE if '#' not in r and r in MEDIA_FILES)==sorted(MEDIA_FILES),'media: the reference does not cover the test sounds')
                for name,decoder in {**VIDEO_FILES,**VIDEO_SOUNDS}.items():
                    require(MEDIA_REFERENCE[name]['decoder']==decoder,'media: %s decoded by %s in the reference'%(name,MEDIA_REFERENCE[name]['decoder']))
                media_build=Path(a.media_codec).resolve();media_report=json.loads((media_build/'report.json').read_text())
                exe=media_build/media_report['reference']['file'];require(sha(exe)==media_report['reference']['sha256'],'Changed Windows media reference tool')
                # A failure here is required at the end, after the product
                # runs (as the deferred pixel checks), so one run shows both.
                try:windows_tool=media_reference_check(exe,[ROOT/'samples/art-resource/assets/media',video_dir],out)
                except RuntimeError as failure:windows_tool={'error':str(failure)}
                deferred.append(('error' not in windows_tool,windows_tool.get('error','')))
                result['media_reference']={'linux':MEDIA_REFERENCE,'remux':MEDIA_REMUX,'windows_tool':windows_tool,'jni_natives':media_report['jni_natives']};save()
        result['apk_sha256']=sha(apk)
        # A5 (art/framework/GPU-HOST.md): ANGLE checked against its build report
        # and the pinned lock, staged beside the resource provider for the GPU runs.
        require(bool(a.angle)==bool(result.get('gpu_requested')),'The GPU profile and the ANGLE build go together')
        if a.angle:
            angle=Path(a.angle).resolve();angle_report=json.loads((angle/'report.json').read_text());lock=Path(__file__).resolve().parents[1]/'art/framework/angle-inputs.lock.json'
            require(angle_report['built'] and angle_report['lock_sha256']==sha(lock) and angle_report['angle']==json.loads(lock.read_text())['angle'],'ANGLE must be built from the pinned lock')
            outputs={row['file']:row['sha256'] for row in angle_report['outputs']}
            for name in ['libEGL.dll','libGLESv2.dll']:
                require(sha(angle/name)==outputs[name],'Changed ANGLE output: '+name);shutil.copyfile(angle/name,native/'runtime'/name)
            result['angle']={'commit':angle_report['angle']['commit'],'build_report_sha256':sha(angle/'report.json'),'libEGL.dll':outputs['libEGL.dll'],'libGLESv2.dll':outputs['libGLESv2.dll']};save()
        else:require(not (native/'runtime/libEGL.dll').exists() and not (native/'runtime/libGLESv2.dll').exists(),'Unverified ANGLE in runtime bundle')
        class Stats(ctypes.Structure):
            _fields_=[(n,ctypes.c_uint64) for n in ['version','appcontainer','vm_created','activity_class_resolved','apk_class_resolved','activity_constructed','lifecycle_called','ui_verified','vm_destroyed','failure_line','threads_left','renderer_threads','process_ended']]
        library=ctypes.WinDLL(str(native/'runtime/AndroDosArtVm.dll'),winmode=0x100|0x800)
        entry=library.AndroDosArtVmFrameworkProbe;entry.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.POINTER(Stats)];entry.restype=ctypes.c_int
        stats=Stats();stats.version=4;status=entry(b'unused',b'unused',ctypes.byref(stats))
        require(status!=0 and stats.appcontainer==stats.vm_created==stats.activity_constructed==0,'Ordinary-token Framework entry admitted a VM')
        product=library.AndroDosArtVmRunApp;product.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.POINTER(Stats)];product.restype=ctypes.c_int
        stats=Stats();stats.version=4;status=product(b'unused',b'unused',ctypes.byref(stats))
        require(status!=0 and stats.appcontainer==stats.vm_created==0,'Ordinary-token product run entry admitted a VM')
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
                        if result['native_hwui_raster_requested']:
                            require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-RenderNode-recording-HWUI-RenderNodeDrawable-raster-all-pixels' in proc.stderr,'Missing RenderNode recording and HWUI raster pixel proof')
                            result['render_node_recording_verified']=True
                    if result['java_images_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-BitmapFactory-ImageDecoder-all-pixels-bounds-sampling-and-rejections' in proc.stderr,'Missing signed Java image decoding proof')
                        result['java_images_verified']=True
                    if result['java_fonts_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-font-builders-default-map-Latin-Hebrew-metrics-pixels-and-rejections' in proc.stderr,'Missing actual signed Java font/text proof')
                        result['java_fonts_verified']=True
                    if result['system_fonts_requested']:
                        require('ANDRODOS_FRAMEWORK_GRAPHICS=original-SystemFonts-XML-files-maps-alias-and-Latin-Hebrew-pixels' in proc.stderr,'Missing actual original system font loading')
                        require('ANDRODOS_FRAMEWORK_SYSTEM=readonly-files-and-font-open-denied' in proc.stderr,'Missing native read-only system ACL proof')
                        # U+FF0B FULLWIDTH PLUS SIGN through the system fallback (Noto Sans SC): a plus, not tofu.
                        result['fullwidth_plus_sign']=fullwidth_plus_sign(proc.stderr)
                        require('Failed to open/read system font configurations' not in proc.stderr,'System font XML initialization recovered from an error')
                        result['system_fonts_verified']=True
                    require('ANDRODOS_FRAMEWORK_RESOURCE=original-APK-and-framework-string-OK' in proc.stderr and 'ANDRODOS_FRAMEWORK_STAGE=Original-resource-JNI-checked' in proc.stderr,'Missing actual managed resource JNI proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=APK-generated-ID-and-string-42' in proc.stderr,'Missing APK-defined resource and executed Java ID proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=original-binary-XML-launcher-manifest' in proc.stderr,'Missing actual binary-XML manifest parsing proof')
                    require('ANDRODOS_FRAMEWORK_RESOURCE=Resources-English-Hebrew-format-and-theme' in proc.stderr,'Missing actual managed Resources locale/format/theme proof')
                result['proof']=proof
                # A5 milestone 3: the default run selects automatically; on the
                # GPU-less runner it must say CPU drawing and why, and run no
                # GPU code (formerly: no GPU line at all).
                if a.angle:result['default_gpu_selection']=require_cpu_fallback(proc.stderr,'Default component run')
                elif a.resources_build:
                    s=require_single_selection(proc.stderr,'Default component run')
                    require(s['select']=='cpu' and s['reason']=='no-gpu-build','The resource module without the GPU profile must draw on the CPU')
                else:require('ANDRODOS_FRAMEWORK_GPU=' not in proc.stderr and 'ANDRODOS_GPU_' not in proc.stderr,'The run without resources must stay on the CPU path')
        if a.angle:
            # The same contained component run with the GPU switch on (WARP):
            # EGL on ANGLE's D3D11 backend and Skia Ganesh GL pixels compared
            # with the CPU raster of the same picture (gpu_check.cpp).
            env=dict(os.environ,ANDRODOS_GPU='warp')
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            (out/'gpu-check.stderr.log').write_text(proc.stderr,encoding='utf-8');(out/'gpu-check.stdout.log').write_text(proc.stdout,encoding='utf-8')
            lines=[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_GPU','ANDRODOS_FRAMEWORK_GPU'))]
            gpu={'exit':proc.returncode,'lines':lines}
            for l in lines:
                key,_,value=l.partition('=')
                if key in ('ANDRODOS_GPU_RENDERER','ANDRODOS_GPU_EGL','ANDRODOS_GPU_GL','ANDRODOS_GPU_ADAPTER','ANDRODOS_GPU_COMPARE'):gpu[key[len('ANDRODOS_GPU_'):].lower()]=value
            result['gpu_check']=gpu;save()
            print(json.dumps({'gpu_check':gpu}),flush=True)
            require(proc.returncode==0 and 'ANDRODOS_FRAMEWORK_GPU=ANGLE-EGL-D3D11-pbuffer-Skia-Ganesh-GL-pixels-match-CPU' in proc.stderr,'GPU check failed in the AppContainer')
            require(gpu.get('egl','').startswith('d3d11-warp|') and 'Microsoft Basic Render Driver' in gpu.get('adapter',''),'GPU check did not run on D3D11 WARP')
            require(json.loads(proc.stdout)['appcontainer']==1,'GPU check left the AppContainer')
            gpu['selection']=require_forced_warp(proc.stderr,'GPU check');save()
            result['gpu_pbuffer_skia_verified']=True;save()
            # A5 stability: the GPU concurrency check (ANDRODOS_GPU_TEST=
            # concurrent-contexts, gpu_check.cpp): Skia's processor pool from
            # four threads, then three GrContexts drawing on three threads at
            # once, as HWUI's RenderThread and the window presenter do in every
            # GPU app process. Without a lock on that pool (windows-skia-gpu.patch)
            # it corrupted the heap. Required; checked after the remaining runs
            # so one run records everything.
            env=dict(os.environ,ANDRODOS_GPU='warp',ANDRODOS_GPU_TEST='concurrent-contexts')
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            (out/'gpu-concurrency.stderr.log').write_text(proc.stderr,encoding='utf-8');(out/'gpu-concurrency.stdout.log').write_text(proc.stdout,encoding='utf-8')
            lines=[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_GPU_SELECT','ANDRODOS_GPU_CONCURRENT_','ANDRODOS_GPU_CONCURRENCY=','ANDRODOS_FRAMEWORK_GPU','ANDRODOS_ENGINE_FAULT','ANDRODOS_ART_CRASH'))]
            module,symbols=crash_symbols(a.symbols)
            concurrency={'exit':proc.returncode,'lines':lines,'crash':module.crash_report(proc.stderr,symbols)}
            contexts=[l for l in lines if l.startswith('ANDRODOS_GPU_CONCURRENT_CONTEXT=')]
            concurrency['passed']=bool(proc.returncode==0 and 'ANDRODOS_FRAMEWORK_GPU=ANGLE-EGL-D3D11-pbuffer-Skia-Ganesh-GL-pixels-match-CPU' in proc.stderr
                and 'ANDRODOS_GPU_CONCURRENT_POOL=threads=4 blocks=960000 corrupt=0' in lines
                and len(contexts)==3 and all(' frames=40 ' in l and l.endswith(' result=passed') for l in contexts)
                and any(l.startswith('ANDRODOS_GPU_CONCURRENCY=passed ') for l in lines) and not concurrency['crash'])
            if concurrency['passed']:concurrency['selection']=require_forced_warp(proc.stderr,'GPU concurrency check')
            result['gpu_concurrency']=concurrency;save()
            print(json.dumps({'gpu_concurrency':concurrency}),flush=True)
            deferred.append((concurrency['passed'],'GPU concurrency check failed: %r'%(concurrency['crash'] or lines[-4:])))
            # A5 milestone 3: ANDRODOS_GPU=0 asks for CPU drawing: selected
            # without enumerating adapters or running any GPU code.
            env=dict(os.environ,ANDRODOS_GPU='0');env.pop('ANDRODOS_GPU_TEST',None)
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            (out/'gpu-off.stderr.log').write_text(proc.stderr,encoding='utf-8')
            s=require_single_selection(proc.stderr,'ANDRODOS_GPU=0 run')
            require(proc.returncode==0 and s['select']=='cpu' and s['reason']=='forced-cpu' and s['adapter']=='none' and not s['skipped'],'ANDRODOS_GPU=0 did not select the CPU: '+s['line'])
            require(not [l for l in proc.stderr.splitlines() if (l.startswith('ANDRODOS_GPU') and not l.startswith('ANDRODOS_GPU_SELECT=')) or l.startswith('ANDRODOS_FRAMEWORK_GPU')],'ANDRODOS_GPU=0 ran GPU code')
            result['gpu_off_selection']=s;save()
            # The ANGLE attribute values of the GPU path (gpu_select.h) are the
            # built ANGLE's own (include/EGL/eglext_angle.h). The hardware device
            # type was written 0x322A until 2026-12-08: ANGLE rejected every
            # hardware display request (EGL_BAD_ATTRIBUTE), on the owner's Intel
            # Iris Xe; CI only ever asked for WARP.
            import re
            header=Path(a.angle).resolve()/'include/EGL/eglext_angle.h';require(header.is_file(),'The built ANGLE headers are missing')
            defined={m.group(1):int(m.group(2),16) for m in re.finditer(r'#define\s+(EGL_\w+)\s+0x([0-9A-Fa-f]+)\b',header.read_text())}
            ours=Path(__file__).resolve().parents[1]/'art/framework/windows/gpu_select.h'
            values={m.group(1):int(m.group(2),16) for m in re.finditer(r'(kAngle\w+)=0x([0-9A-Fa-f]+)',ours.read_text())}
            names={'kAnglePlatform':'EGL_PLATFORM_ANGLE_ANGLE','kAnglePlatformType':'EGL_PLATFORM_ANGLE_TYPE_ANGLE','kAnglePlatformTypeD3D11':'EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE',
                'kAngleDeviceType':'EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE','kAngleDeviceTypeHardware':'EGL_PLATFORM_ANGLE_DEVICE_TYPE_HARDWARE_ANGLE',
                'kAngleDeviceTypeWarp':'EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE','kAngleLuidHigh':'EGL_PLATFORM_ANGLE_D3D_LUID_HIGH_ANGLE','kAngleLuidLow':'EGL_PLATFORM_ANGLE_D3D_LUID_LOW_ANGLE'}
            compared={k:{'ours':hex(values.get(k,-1)),'angle':hex(defined.get(v,-1))} for k,v in names.items()}
            result['angle_attribute_values']=compared;save()
            require(all(values.get(k) is not None and values.get(k)==defined.get(v) for k,v in names.items()),'GPU path attribute values differ from ANGLE\'s: %r'%compared)
            # The owner's code path on a GPU-less host (ANDRODOS_GPU_TEST=luid-candidate):
            # automatic selection asks ANGLE for a hardware display by LUID (here the
            # Basic Render Driver's, the only adapter), self-checks it, and then draws
            # on the CPU (a software adapter is never used automatically).
            env=dict(os.environ,ANDRODOS_GPU_TEST='luid-candidate');env.pop('ANDRODOS_GPU',None)
            proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=240,env=env)
            (out/'gpu-luid-candidate.stderr.log').write_text(proc.stderr,encoding='utf-8')
            s=require_single_selection(proc.stderr,'LUID candidate run')
            lines=[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_GPU','ANDRODOS_FRAMEWORK_GPU'))]
            result['gpu_luid_candidate']={'exit':proc.returncode,'selection':s,'lines':lines};save()
            print(json.dumps({'gpu_luid_candidate':result['gpu_luid_candidate']}),flush=True)
            require(proc.returncode==0 and json.loads(proc.stdout)['appcontainer']==1,'The LUID candidate run failed or left the AppContainer')
            require(s['select']=='cpu' and s['reason']=='luid-candidate-checked' and s['test']=='luid-candidate' and s['adapter'].startswith(WARP_ADAPTER) and s['adapter'].endswith(' (test candidate)'),
                'The hardware display request by LUID did not open and pass the self-check: %s'%s['line'])
            display=[l for l in lines if l.startswith('ANDRODOS_GPU_DISPLAY=')]
            require(len(display)==1 and re.fullmatch(r'ANDRODOS_GPU_DISPLAY=attempt=luid luid=0x[0-9a-f]{8}:0x[0-9a-f]{8} luid_match=1',display[0]),'No display opened by LUID: %r'%display)
            require(any(l.startswith('ANDRODOS_GPU_EGL=d3d11-hardware|') for l in lines) and any(l.startswith('ANDRODOS_GPU_COMPARE=') for l in lines),'The LUID display was not self-checked: %r'%lines)
            require(not [l for l in lines if l.startswith(('ANDRODOS_GPU_DISPLAY_ERROR','ANDRODOS_GPU_ANGLE_DEBUG','ANDRODOS_GPU_LOAD_ERROR','ANDRODOS_FRAMEWORK_GPU'))],'Unexpected GPU lines in the LUID candidate run: %r'%lines)
            require('ANDRODOS_GPU_HWUI' not in proc.stderr and 'ANDRODOS_GPU_PRESENTER' not in proc.stderr,'The LUID candidate run drew on the GPU')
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
            require(activity_proof['passed'] is True and activity_proof['lifecycle_called'] is True and activity_proof['renderer_threads']==0,'Activity lifecycle not verified')
            default_cpu(proc.stderr,'Activity host run')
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
            window_stderr=proc.stderr
            (out/'window-host.stderr.log').write_text('\n'.join(l for l in proc.stderr.splitlines() if not l.startswith(('ANDRODOS_WINDOW_FRAME_BMP=','ANDRODOS_WINDOW_FRAME_FULL=')))+'\n',encoding='utf-8')
            (out/'window-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
            result['window_host']=window;save()
            print(json.dumps({'window_host':window}),flush=True)
            require(proc.returncode==0,'Window host run failed')
            # A5 milestone 3 (formerly: no GPU line at all): CPU drawing selected
            # for want of a hardware adapter, every frame drawn by software.
            window['gpu_selection']=default_cpu(proc.stderr,'Default window run')
            window['frame_stats']=require_software_frames(proc.stderr,'Default window run')
            for marker in ['Original-ActivityThread-attached','Main-Looper-finished','Original-lifecycle-and-context-checked','Original-window-first-frame-drawn','Original-window-click-handled','Original-window-Hebrew-text-typed',
                           'Original-window-keys-handled','Original-window-resized','Original-window-hover-and-wheel',
                           'Original-window-closed','Original-window-UI-verified','Framework-threads-quit']:
                require('ANDRODOS_ACTIVITY_STAGE='+marker in proc.stderr,'Missing window host stage: '+marker)
            frames=['window-first-frame.bmp','window-after-click.bmp','window-after-typing.bmp','window-after-keys.bmp']
            require(all(name in window for name in frames) and len({window[name] for name in frames})==4,'Missing distinct window frame evidence')
            window_proof=json.loads(proc.stdout)
            require(window_proof['passed'] is True and window_proof['lifecycle_called'] is True and window_proof['renderer_threads']==0,'Window host lifecycle not verified')
            # The fixture's UI is verified (every window check passed); ordinary
            # APKs are not claimed until the product run mode and real apps pass.
            require(window_proof['ui_verified'] is True and window_proof['ordinary_apk_supported'] is False,'Window host UI not verified')
            require(window_proof['appcontainer']==1 and window_proof['host_read']==window_proof['peer_read']==-5 and window_proof['unlisted_handle_exposed']==0,'Window host isolation failed')
            # A2: the window host verified drawing, click, Hebrew text, keys,
            # resize, hover/wheel and close for the signed APK (above).
            result['window_click_verified']=True;result['ui_verified']=True;save()
            if a.angle:
                # A5 (art/framework/GPU-HOST.md): the same window gate with the GPU
                # switch on (WARP). The compositor gives the window an EGLSurface
                # over its HWND and presents every frame through ANGLE's D3D11
                # swap chain on its presenter thread; readWindow reads what the
                # desktop composed (PrintWindow PW_RENDERFULLCONTENT; the GDI
                # print path paints nothing for a GPU window) and must equal the
                # layer's frame pixel for pixel. Click, text, keys, resize,
                # hover/wheel and close must all still pass.
                env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='2',ANDRODOS_GPU='warp')
                proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=300,env=env)
                gpu_window={'exit':proc.returncode,'lines':[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_ACTIVITY_STAGE','ANDRODOS_ACTIVITY_RESULT','ANDRODOS_GPU'))]}
                gpu_bitmaps=[l.split('=',1)[1] for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_WINDOW_FRAME_BMP=')]
                for name,encoded in zip(['gpu-window-first-frame.bmp','gpu-window-after-click.bmp','gpu-window-after-typing.bmp','gpu-window-after-keys.bmp'],gpu_bitmaps):
                    frame=base64.b64decode(encoded,validate=True)
                    if frame[:2]==b'BM':(out/name).write_bytes(frame);gpu_window[name]=hashlib.sha256(frame).hexdigest()
                (out/'gpu-window-host.stderr.log').write_text('\n'.join(l for l in proc.stderr.splitlines() if not l.startswith(('ANDRODOS_WINDOW_FRAME_BMP=','ANDRODOS_WINDOW_FRAME_FULL=')))+'\n',encoding='utf-8')
                (out/'gpu-window-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
                readbacks=[l.split('=',1)[1] for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_GPU_WINDOW_READBACK=')]
                gpu_window['readbacks']=readbacks
                presenter=[l.split('=',1)[1] for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_GPU_PRESENTER=')]
                gpu_window['presenter']=presenter[0] if presenter else None
                result['gpu_window_host']=gpu_window;save()
                print(json.dumps({'gpu_window_host':gpu_window}),flush=True)
                require(proc.returncode==0,'GPU window host run failed')
                for marker in ['Original-window-first-frame-drawn','Original-window-click-handled','Original-window-Hebrew-text-typed','Original-window-keys-handled',
                               'Original-window-resized','Original-window-hover-and-wheel','Original-window-closed','Original-window-UI-verified','Framework-threads-quit']:
                    require('ANDRODOS_ACTIVITY_STAGE='+marker in proc.stderr,'Missing GPU window host stage: '+marker)
                require('ANDRODOS_GPU_BRIDGE=installed' in proc.stderr and 'ANDRODOS_GPU_FALLBACK' not in proc.stderr and 'ANDRODOS_GPU_WINDOW=cpu-fallback' not in proc.stderr,'GPU presentation fell back to the CPU path')
                require(gpu_window['presenter'] and gpu_window['presenter'].startswith('d3d11-warp|Microsoft Basic Render Driver'),'GPU presenter not on D3D11 WARP')
                require('ANDRODOS_GPU_WINDOW_SURFACE=created' in proc.stderr and 'ANDRODOS_GPU_WINDOW_PRESENT_SIZE=' in proc.stderr,'No EGL window surface presented')
                # Each reading: all/total, the part on the desktop as composed
                # (PW_RENDERFULLCONTENT) and the whole back buffer the GPU drew.
                def complete(reading):
                    parts=dict(p.split('=',1) for p in reading.split()[1:]);total=reading.split()[0].split('/')
                    desktop=parts['desktop'].split('/');swapchain=parts['swapchain'].split('/')
                    return total[0]==total[1] and desktop[0]==desktop[1] and int(desktop[1])>0 and swapchain[0]==swapchain[1]==total[1]
                require(readbacks and all(complete(r) for r in readbacks),'GPU-presented window pixels differ from the frame')
                require('ANDRODOS_GPU_SWAP_ERROR' not in proc.stderr and 'ANDRODOS_GPU_WINDOW_SURFACE_ERROR' not in proc.stderr,'EGL presentation error')
                # A5 milestone 2: the frames come from HWUI's own GL pipeline
                # (ThreadedRenderer, RenderThread, SkiaOpenGLPipeline over
                # ANGLE on WARP), never from ViewRootImpl.drawSoftware.
                hwui_lines=[l for l in proc.stderr.splitlines() if l.startswith('ANDRODOS_GPU_HWUI')]
                gpu_window['hwui']=[l for l in hwui_lines if not l.startswith('ANDRODOS_GPU_HWUI_SWAP=')][:40]
                swaps=[l for l in hwui_lines if l.startswith('ANDRODOS_GPU_HWUI_SWAP=')];gpu_window['hwui_swaps']=swaps
                require('ANDRODOS_GPU_HWUI=installed' in proc.stderr and 'ANDRODOS_GPU_HWUI=cpu-fallback' not in proc.stderr,'HWUI GPU renderer not installed')
                egl=[l.split('=',1)[1] for l in hwui_lines if l.startswith('ANDRODOS_GPU_HWUI_EGL=')]
                require(egl and egl[0].startswith('d3d11-warp|Microsoft Basic Render Driver') and '|ANGLE (' in egl[0],'HWUI EGL not on ANGLE D3D11 WARP')
                require('ANDRODOS_GPU_HWUI_VIEW=hardware-accelerated=true renderer=true' in proc.stderr,'The window was not drawn by the hardware renderer')
                require(any(l.startswith('ANDRODOS_GPU_HWUI_SURFACE=') for l in hwui_lines),'No HWUI EGL window surface')
                require(swaps and all(l.endswith(' thread=RenderThread') for l in swaps),'Frames were not swapped on the RenderThread')
                counts=[dict(p.split('=',1) for p in l.split('=',1)[1].split()) for l in hwui_lines if l.startswith('ANDRODOS_GPU_HWUI_FRAMES=')]
                gpu_window['hwui_frames']=counts
                require(counts and all(c['software']=='0' and int(c['hwui'])>0 and c['frame']=='hwui' for c in counts),'A window frame came from drawSoftware, not HWUI')
                # A5 milestone 3: the explicit switch selects WARP, and the whole
                # run's frames (not only those read back) came from HWUI.
                gpu_window['selection']=require_forced_warp(proc.stderr,'GPU window run')
                gpu_window['frame_stats']=require_hwui_frames(proc.stderr,'GPU window run')
                # A6: the self-check's and each GPU context's shader time (startup).
                gpu_window['shaders']=[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_GPU_SHADERS=','ANDRODOS_GPU_COMPARE=','ANDRODOS_GPU_SHADER_CACHE=','ANDRODOS_GPU_FRAMES=','ANDRODOS_GPU_FRAME_PATH'))]
                require(not any(l.startswith(('ANDRODOS_GPU_HWUI_READBACK_ERROR','ANDRODOS_GPU_HWUI_RESIZE_ERROR','ANDRODOS_GPU_HWUI_EGL_ERROR')) for l in hwui_lines),'HWUI EGL error')
                # Pixels: the GPU run's first frame against the CPU run's.
                cpu_frames=full_frames(window_stderr);gpu_frames=full_frames(proc.stderr)
                require(cpu_frames and gpu_frames and cpu_frames[0]['source']=='software' and gpu_frames[0]['source']=='hwui','Missing full first frames')
                cpu0,gpu0=cpu_frames[0],gpu_frames[0]
                require((cpu0['width'],cpu0['height'])==(gpu0['width'],gpu0['height']),'GPU and CPU first frames differ in size')
                write_png(out/'cpu-first-frame.png',cpu0['width'],cpu0['height'],cpu0['pixels'])
                write_png(out/'gpu-first-frame.png',gpu0['width'],gpu0['height'],gpu0['pixels'])
                regions=[]
                for l in hwui_lines:
                    if l.startswith('ANDRODOS_GPU_HWUI_REGION='):
                        kind,view,left,top,right,bottom,z=l.split('=',1)[1].split()
                        regions.append({'kind':kind,'view':view,'left':int(left),'top':int(top),'right':int(right),'bottom':int(bottom),'z':float(z.split('=')[1])})
                gpu_window['scrollbar']=[l.split('=',1)[1] for l in hwui_lines if l.startswith('ANDRODOS_GPU_HWUI_SCROLLBAR=')]
                stats=compare_frames(cpu0,gpu0,cpu0['width'],cpu0['height'],regions=regions);gpu_window['first_frame_vs_cpu']=stats
                result['gpu_window_host']=gpu_window;save()
                print(json.dumps({'gpu_first_frame_vs_cpu':stats}),flush=True)
                # Thresholds: every pixel farther than 12 px from an edge of the
                # CPU frame identical; at least 99% of all pixels identical and
                # 99.5% within 8 levels per channel.
                # The pixel gate (checked after the remaining runs, so one run
                # records every result):
                # (a) every pixel more than 12 px from an edge of the CPU frame
                #     identical;
                # (b) outside the regions the app's own view tree reported
                #     (ANDRODOS_GPU_HWUI_REGION) no pixel more than 8 levels
                #     apart, and at least 99.9% of those pixels identical;
                # (c) inside EditTexts no pixel more than 8 levels apart;
                # (d) differences over 8 only in the elevation-shadow and
                #     scrollbar regions Android's hardware renderer draws
                #     differently; every region inside the window, and shadow
                #     plus scrollbar regions together at most 10% of it;
                # (e) the app reported regions.
                width,height=cpu0['width'],cpu0['height']
                kinds={'elevation-shadow','scrollbar','edittext'}
                deferred.append((bool(regions),'The app reported no renderer regions'))
                deferred.append((all(r['kind'] in kinds and 0<=r['left']<r['right']<=width and 0<=r['top']<r['bottom']<=height for r in regions),'A renderer region is unknown or outside the window'))
                allowed=[r for r in regions if r['kind'] in ('elevation-shadow','scrollbar')]
                covered=sum(1 for y in range(height) for x in range(width) if any(r['left']<=x<r['right'] and r['top']<=y<r['bottom'] for r in allowed)) if allowed else 0
                stats['shadow_and_scrollbar_pixels']=covered;gpu_window['first_frame_vs_cpu']=stats;save()
                deferred.append((covered*10<=width*height,'Shadow and scrollbar regions cover more than 10% of the window'))
                deferred.append((stats['differing_away_from_edges']==0,'GPU frame differs from the CPU frame away from edges'))
                outside=stats['outside_regions']
                deferred.append((outside['over_8']==0 and outside['exact']*1000>=outside['pixels']*999,'GPU frame differs from the CPU frame outside the renderer regions'))
                deferred.append((all(r['over_8']==0 for r in stats['regions'] if r['kind']=='edittext'),'GPU frame differs by more than 8 levels in an EditText'))
                gpu_proof=json.loads(proc.stdout)
                require(gpu_proof['ui_verified'] is True and gpu_proof['appcontainer']==1 and gpu_proof['host_read']==gpu_proof['peer_read']==-5,'GPU window run not verified in the AppContainer')
                require(gpu_proof['renderer_threads']==1 and gpu_proof['vm_destroyed'] is True,'GPU window run: renderer threads not reported or VM not destroyed')
                result['gpu_window_presentation_verified']=True;result['gpu_hwui_pipeline_verified']=True;save()
                if a.gpu_stress>0:
                    # A5 stability: the same GPU window gate again and again
                    # (the intermittent crash in HWUI's flush); checked after
                    # the remaining runs.
                    stress=gpu_window_stress(args,out,a.gpu_stress,crash_symbols(a.symbols))
                    result['gpu_window_stress']=stress;save()
                    deferred.append((stress['passed']==stress['count'],'GPU window stress: %d of %d runs passed, %d faulted'%(stress['passed'],stress['count'],stress['faulted'])))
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
            require(persistence_proof['passed'] is True and persistence_proof['appcontainer']==1 and persistence_proof['host_read']==persistence_proof['peer_read']==-5 and persistence_proof['renderer_threads']==0,'Persistence isolation failed')
            # Two app processes (saving, then restoring), each on the CPU.
            persistence['gpu_selection']=default_cpu(proc.stderr,'Default persistence runs',processes=2)
            persistence['frame_stats']=require_software_frames(proc.stderr,'Default persistence runs',processes=2)
            result['app_state_restored']=True;save()
            if a.angle:
                # A5 milestone 2: the same two runs with HWUI's GPU renderer. Its
                # processes end after their report (HWUI's RenderThread never
                # ends), so the first run's writes must survive that end.
                env=dict(os.environ,ANDRODOS_ACTIVITY_HOST='3',ANDRODOS_GPU='warp')
                proc=subprocess.run(args,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=480,env=env)
                gpu_persistence={'exit':proc.returncode,'lines':[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_ACTIVITY_STAGE','ANDRODOS_ACTIVITY_RESULT','ANDRODOS_PERSISTENCE','ANDRODOS_GPU_HWUI='))]}
                (out/'gpu-persistence-host.stderr.log').write_text('\n'.join(l for l in proc.stderr.splitlines() if not l.startswith(('ANDRODOS_WINDOW_FRAME_BMP=','ANDRODOS_WINDOW_FRAME_FULL=')))+'\n',encoding='utf-8')
                (out/'gpu-persistence-host.stdout.log').write_text(proc.stdout,encoding='utf-8')
                result['gpu_persistence_host']=gpu_persistence;save()
                print(json.dumps({'gpu_persistence_host':gpu_persistence},ensure_ascii=False),flush=True)
                require(proc.returncode==0,'GPU persistence run failed')
                require('ANDRODOS_GPU_HWUI=installed' in proc.stderr and 'ANDRODOS_GPU_HWUI=cpu-fallback' not in proc.stderr,'GPU persistence run without HWUI')
                require('ANDRODOS_PERSISTENCE_FIRST_RUN=passed' in proc.stderr and 'ANDRODOS_ACTIVITY_STAGE=Original-app-state-restored' in proc.stderr,'App state not restored with the GPU renderer')
                gpu_persistence_proof=json.loads(proc.stdout)
                require(gpu_persistence_proof['passed'] is True and gpu_persistence_proof['appcontainer']==1 and gpu_persistence_proof['host_read']==gpu_persistence_proof['peer_read']==-5 and gpu_persistence_proof['renderer_threads']==1,'GPU persistence isolation failed')
                gpu_persistence['selection']=require_forced_warp(proc.stderr,'GPU persistence runs',processes=2)
                gpu_persistence['frame_stats']=require_hwui_frames(proc.stderr,'GPU persistence runs',processes=2)
                # A6 shader cache: the second process (the same app data) takes the
                # programs the first compiled from the app's EGL blob cache file.
                cache=shader_cache_stats(proc.stderr);gpu_persistence['shader_cache']=cache
                require(len(cache)==2 and all(c['file']!='none' and c['save_errors']==0 for c in cache) and cache[0]['stores']>0 and cache[1]['loaded']>0 and cache[1]['hits']>0,
                    'GPU persistence runs: the shader cache was not hit by the second process: %r'%cache)
                gpu_persistence['shaders']=[l for l in proc.stderr.splitlines() if l.startswith(('ANDRODOS_GPU_SHADERS=','ANDRODOS_GPU_COMPARE=','ANDRODOS_GPU_SHADER_CACHE=','ANDRODOS_GPU_FRAMES=','ANDRODOS_GPU_FRAME_PATH'))]
                result['gpu_app_state_restored']=True;save()
            # A3 product run (art/framework/ACTIVITY-HOST.md "Product run"). Required.
            result['product_run']=product_run(engine,native/'runtime',apk,f,out,gpu_built=bool(a.angle));result['product_run_verified']=True;save()
            if a.angle:
                # A5 milestone 3, test-only faults (gpu_select.h): the same three
                # product runs with every check. A failing GPU self-check under
                # automatic selection must leave the app on the CPU; a device
                # lost while HWUI draws must leave it drawing in software.
                result['product_run_self_check_fail']=product_run(engine,native/'runtime',apk,f,out,'self-check-fail')
                result['gpu_self_check_failure_falls_back']=True;save()
                result['product_run_device_lost']=product_run(engine,native/'runtime',apk,f,out,'device-lost')
                # After the loss the windows are drawn in software and painted
                # with GDI: what they show is what the CPU path's runs showed.
                for cpu_run,lost_run in zip(result['product_run'][:3],result['product_run_device_lost'][:3]):
                    require(lost_run['start_bmp']==cpu_run['start_bmp'] and lost_run['after_click_bmp']==cpu_run['after_click_bmp'],
                        'run %d: the window after the device loss differs from the CPU path\'s'%cpu_run['run'])
                result['gpu_device_loss_falls_back']=True;save()
        for value,message in deferred:require(value,message)
        result['passed']=True
    except BaseException as e:result['error']=str(e);raise
    finally:
        # Never leave unverified staged files that a later engine run would mount.
        shutil.rmtree(native/'runtime/system',ignore_errors=True)
        for name in ['libEGL.dll','libGLESv2.dll']:(native/'runtime'/name).unlink(missing_ok=True)
        save()
if __name__=='__main__':main()
