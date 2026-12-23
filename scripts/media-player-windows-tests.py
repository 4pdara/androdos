"""MediaPlayer on Windows (art/framework/MEDIA-HOST.md, milestone 3): the
signed media player fixture (samples/art-media-player) run by run-app inside
its AppContainer, driven from outside as a user does.

The app plays the AVC + AAC clip of the video fixtures (synthesized frames,
encoded by the pinned FFmpeg; art/framework/media-video-fixture.lock.json)
from a file into a SurfaceView through android.media.MediaPlayer: the
original MediaPlayer JNI and libmedia client, NuPlayer with the original
Codec2 AVC and AAC decoders, the video through the codec's Surface into the
compositor, the sound through the AudioSink over the host AudioTrack. It
plays to the end, seeks to 500 ms, plays to the end again and reports its
callbacks (player.txt).

Runs, each a separate run-app process over a fresh profile: with --angle the
default pass (automatic selection: CPU drawing on the GPU-less runner, the
CPU fallback) and the GPU pass (ANDRODOS_GPU=warp: HWUI over ANGLE D3D11
WARP); without --angle the CPU pass only. Each run must show:
- the callbacks: prepared with the clip's duration (1000 ms) and size
  (320x240), MEDIA_INFO_VIDEO_RENDERING_START, two completions with the seek
  between them;
- every picture of the first playback rendered to the SurfaceView's queue in
  presentation order (frames 0..29), the second playback from the seek point
  (500 ms) to the last picture, each run paced by the player's clock (the
  drift of the shown time from the media time, after a run's first picture,
  at most 50 ms: A/V sync, as NuPlayer anchors its clock on the sound);
- the sound of the first playback (the PCM NuPlayer wrote into the AudioSink,
  until the seek flushed it) equal to the decoders' Linux reference decode
  of the clip's AAC track, and the host AudioTrack's stream line for it;
- the pictures in the window: the compositor's samples of the SurfaceView
  layer (the clip's red patch, and its grey patch whose level gives the
  frame shown), and the window as read back from outside after the second
  completion: the red patch, and the last frame's grey (Y 219 -> RGB 236).
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
require, sha = tests.require, tests.sha
spec = importlib.util.spec_from_file_location('app_windows_run', ROOT / 'scripts/app-windows-run.py')
apps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(apps)

APP_ID = 'com.androdos.mediaplayerfixture'
CLIP = 'clip-avc.mp4'
# The clip's presentation times: frame i at i/30 s, truncated to the
# microsecond as the MPEG-4 extractor gives them (the Linux reference decode's
# first_us and last_us; main() checks them against it).
FRAME_US = [i * 1000000 // 30 for i in range(30)]
# The fixture's SurfaceView is 640x480, the clip 320x240 (scaled by 2): its
# red patch (16,16)-(112,80) and grey patch (208,16)-(304,80) have their
# centres at (128,96) and (512,96) in the view, the compositor's samples at
# 20%/80% of the width and 20% of the height.
VIEW = (640, 480)
RED_AT, GREY_AT = (128, 96), (512, 96)
RED = (255, 0, 0)


def grey_of(frame):
    """The RGB level of frame N's grey patch (Y = 16 + 7 N, BT.601 limited range)."""
    return max(0, min(255, round(1.164383 * 7 * frame)))


def close_to(pixel, color, tolerance):
    return pixel is not None and all(abs(a - b) <= tolerance for a, b in zip(pixel, color))


def bmp_pixel(bmp, x, y):
    width = int.from_bytes(bmp[18:22], 'little', signed=True)
    height = int.from_bytes(bmp[22:26], 'little', signed=True)
    if x < 0 or y < 0 or x >= width or y >= abs(height):
        return None
    stride = (width * 3 + 3) & ~3
    row = abs(height) - 1 - y if height > 0 else y
    at = 54 + row * stride + x * 3
    return (bmp[at + 2], bmp[at + 1], bmp[at])


def read_lines(path):
    rows = {}
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            for field in line.split():
                if '=' in field:
                    key, value = field.split('=', 1)
                    rows.setdefault(key, []).append(value)
    return rows


def fields(line):
    return dict(f.split('=', 1) for f in line.split()[1:] if '=' in f)


def run(mode, engine, runtime, apk, framework, out, ui, gpu_built):
    """One run-app process of the fixture over a fresh profile and data directory."""
    root = Path(tempfile.gettempdir()) / 'AndroDos player שלום'
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    env = dict(os.environ)
    for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
        env.pop(variable, None)
    if mode == 'gpu':
        env['ANDRODOS_GPU'] = 'warp'
    composed = mode == 'gpu'
    name = 'player-' + mode
    record = {'mode': mode}
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        record['window_seconds'] = round(time.time() - started, 1)
        # While it plays: the window read back from outside, the grey level of
        # the frame it shows (where the fixture reports its SurfaceView).
        seen = []
        end = time.time() + 240
        while time.time() < end and proc.poll() is None and not (files / 'done.txt').is_file():
            try:
                seen.append(ui.capture(h, composed))
            except RuntimeError:
                pass
            seen = seen[-100:]
            time.sleep(0.1)
        record['done'] = apps_wait(lambda: (files / 'done.txt').is_file(), 60)
        record['player'] = read_lines(files / 'player.txt')
        geometry = (record['player'].get('geometry') or ['0,0,0,0'])[-1]
        gx, gy, gw, gh = map(int, geometry.split(','))
        record['geometry'] = [gx, gy, gw, gh]
        record['grey_levels_seen_while_playing'] = sorted({bmp_pixel(s, gx + GREY_AT[0], gy + GREY_AT[1])[0] for s in seen
                                                          if bmp_pixel(s, gx + GREY_AT[0], gy + GREY_AT[1]) is not None})
        time.sleep(1)
        # After the second completion: the last frame stays shown.
        shot = ui.capture(h, composed)
        (out / (name + '-window.bmp')).write_bytes(shot)
        record['window_red'] = bmp_pixel(shot, gx + RED_AT[0], gy + RED_AT[1])
        record['window_grey'] = bmp_pixel(shot, gx + GREY_AT[0], gy + GREY_AT[1])
        record['window_outside_view'] = bmp_pixel(shot, gx + gw + 20, gy + gh // 2)
        h = ui.window(5) or h
        if proc.poll() is None:
            ui.close(h)
        proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    try:
        record['proof'] = json.loads(output.get('stdout', '') or 'null')
    except ValueError:
        record['proof'] = None
    lines = stderr.splitlines()
    record['video_render'] = [fields(l) for l in lines if l.startswith('ANDRODOS_VIDEO_RENDER ')]
    record['player_audio'] = [fields(l) for l in lines if l.startswith('ANDRODOS_PLAYER_AUDIO ')]
    record['audio_tracks'] = [l for l in lines if l.startswith('ANDRODOS_AUDIO_TRACK ')]
    record['media_lines'] = [l for l in lines if l.startswith(('ANDRODOS_MEDIA_JNI', 'ANDRODOS_MEDIA_CODEC_LIST'))][:20]
    surface = [fields(l) for l in lines if l.startswith('ANDRODOS_SURFACE_FRAME ')]
    record['surface_frames'] = [s for s in surface if s.get('size') == '%dx%d' % VIEW]
    record['surface_lines'] = len(surface)
    record['player_lines'] = [l for l in lines if l.startswith(('ANDRODOS_MEDIA_PLAYER ', 'ANDRODOS_MEDIA_SURFACE ', 'ANDRODOS_MEDIA_CODEC_CONFIGURE ',
                                                                'ANDRODOS_MEDIA_CODEC_STATS ', 'ANDRODOS_PLAYER_AUDIO_CLOCK '))][:300]
    # Where the time went (for reading a failure; nothing is checked here): the
    # output's opening, each picture's release and the processors' idle and
    # this process's own time at it.
    record['timing_lines'] = [l for l in lines if l.startswith(('ANDRODOS_AUDIO_OUTPUT ', 'ANDRODOS_VIDEO_FRAME '))][:200]
    record['gpu'] = {'lines': [l for l in lines if l.startswith(('ANDRODOS_GPU_SELECT=', 'ANDRODOS_GPU_HWUI=', 'ANDRODOS_GPU_PRESENTER='))][:20],
                     'selection': tests.gpu_selections(stderr), 'frame_stats': tests.frame_stats(stderr)}
    try:
        if mode == 'gpu':
            tests.require_forced_warp(stderr, name)
            tests.require_hwui_frames(stderr, name)
        elif gpu_built:
            tests.require_cpu_fallback(stderr, name)
            tests.require_software_frames(stderr, name)
        record['gpu']['passed'] = True
    except RuntimeError as error:
        record['gpu']['passed'] = False
        record['gpu']['error'] = str(error)
    try:
        record['app_paths'] = tests.require_guest_paths(stderr, name, tests.host_private_strings(root), APP_ID)
        # The environment the app sees (ANDRODOS_APP_ENV): an Android app process's.
        record['app_environment'] = tests.require_guest_environment_line(stderr, name, APP_ID)
        record['guest_paths_ok'] = True
    except RuntimeError as error:
        record['guest_paths_ok'] = False
        record['guest_paths_error'] = str(error)
    return record


def apps_wait(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return condition()


def check(record, audio, failures):
    name = 'player-' + record['mode']
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    proof = record.get('proof') or {}
    need(not record.get('error'), 'driver error %s' % record.get('error'))
    need(record.get('exit') == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'the app did not run and close cleanly')
    need(proof.get('appcontainer') == 1 and proof.get('host_read') == -5, 'not isolated in its AppContainer')
    need(record.get('done') is True, 'the fixture did not finish its run')
    need(record['gpu'].get('passed'), 'renderer: %s' % record['gpu'].get('error'))
    need(record.get('guest_paths_ok'), 'guest paths: %s' % record.get('guest_paths_error'))
    # The callbacks, as the app reported them.
    p = record.get('player') or {}
    need('error' not in p, 'MediaPlayer error: %r' % p.get('error'))
    need(p.get('prepared') == ['1'] and p.get('duration_ms', [None])[0] == '1000' and p.get('video', [None])[0] == '320x240',
         'prepared: %r %r %r' % (p.get('prepared'), p.get('duration_ms'), p.get('video')))
    need(p.get('playing') == ['true'], 'isPlaying after start: %r' % p.get('playing'))
    need(p.get('video_size') and p['video_size'][0] == '320x240', 'onVideoSizeChanged: %r' % p.get('video_size'))
    need(p.get('rendering_start'), 'no MEDIA_INFO_VIDEO_RENDERING_START')
    need(p.get('surface') and p['surface'][0] == '%dx%d' % VIEW, 'SurfaceView size %r' % p.get('surface'))
    need(p.get('completion') == ['1', '2'], 'completions %r' % p.get('completion'))
    need(p.get('seek_complete') == ['1'], 'seek %r' % p.get('seek_complete'))
    positions = p.get('position_ms') or []
    need(len(positions) == 3 and abs(int(positions[0]) - 1000) <= 40 and abs(int(positions[1]) - 500) <= 40 and abs(int(positions[2]) - 1000) <= 40,
         'positions at completion, seek, completion: %r' % positions)
    elapsed = [int(v) for v in p.get('elapsed_ms') or []]
    need(len(elapsed) == 2 and 900 <= elapsed[0] <= 2500 and 400 <= elapsed[1] <= 2000, 'playback durations %r ms' % elapsed)
    # The pictures through the codec's Surface: every frame of the first
    # playback, the second from the seek point, paced by the player's clock.
    render = [r for r in record['video_render'] if r.get('codec') == 'c2.android.avc.decoder']
    need(len(render) == 2, 'video render runs %r' % record['video_render'])
    if len(render) == 2:
        first, second = render
        need(first['frames'] == '30' and first['first_pts_us'] == '0' and first['last_pts_us'] == str(FRAME_US[-1]),
             'first playback pictures %r' % first)
        # From the seek point (frame 15 at 500 ms; NuPlayer may show the
        # picture just before it first) to the last picture, none skipped.
        start = int(second['first_pts_us'])
        need(start in (FRAME_US[14], FRAME_US[15]) and second['last_pts_us'] == str(FRAME_US[-1]) and
             int(second['frames']) == 30 - FRAME_US.index(start), 'second playback pictures %r' % second)
        for run in render:
            need(int(run['skew_spread_us']) <= 50000 and run['late_frames'] == '0', 'A/V sync (drift after the first picture, late pictures): %r' % run)
    # The codec's pictures reached the compositor as a producer's frames
    # (counted apart from the view hierarchy's software and HWUI frames).
    producer = int((record['gpu'].get('frame_stats') or {}).get('producer', '0'))
    need(producer >= 45, 'pictures queued to the compositor: %d' % producer)
    need(any(l == 'ANDRODOS_MEDIA_CODEC_CONFIGURE codec=c2.android.avc.decoder surface=1 host_queue=1' for l in record['player_lines']),
         'the AVC decoder was not configured with the SurfaceView\'s queue: %r' % record['player_lines'][:20])
    # The sound of the first playback: the decoders' reference PCM.
    segments = record['player_audio']
    need(segments and segments[0].get('frames') == str(audio['bytes'] // 4) and segments[0].get('sha256') == audio['sha256'] and
         segments[0].get('rate') == '48000' and segments[0].get('channels') == '2',
         'first playback sound %r, reference %d frames %s' % (segments[:1], audio['bytes'] // 4, audio['sha256']))
    need(any(' rate=48000 channels=2 format=0x1 mode=stream ' in l for l in record['audio_tracks']), 'host AudioTrack stream %r' % record['audio_tracks'])
    # The compositor's samples of the SurfaceView's layer: the red patch in
    # every composed frame, and the grey patch's level rising with the frames.
    frames = record['surface_frames']
    reds = [tuple(int(s.split(',')[0][i:i + 2], 16) for i in (0, 2, 4)) for s in (f['samples'] for f in frames)]
    greys = [int(s.split(',')[1][0:2], 16) for s in (f['samples'] for f in frames)]
    record['composed_grey_levels'] = sorted(set(greys))
    need(len(frames) >= 30 and all(close_to(r, RED, 24) for r in reds), 'composed SurfaceView frames %d, red samples %r' % (len(frames), sorted(set(reds))[:8]))
    expected = {grey_of(i) for i in range(30)}
    matched = {g for g in greys if any(abs(g - e) <= 6 for e in expected)}
    need(len(matched) >= 20 and any(abs(g - grey_of(29)) <= 6 for g in greys) and any(abs(g - grey_of(0)) <= 6 for g in greys),
         'composed grey levels %r' % record['composed_grey_levels'])
    # The window read back from outside after the second completion.
    need(close_to(record.get('window_red'), RED, 24), 'window red patch %r' % (record.get('window_red'),))
    need(close_to(record.get('window_grey'), (grey_of(29),) * 3, 12), 'window last frame grey %r (frame 29: %d)' % (record.get('window_grey'), grey_of(29)))
    need(close_to(record.get('window_outside_view'), (255, 255, 255), 8), 'window background beside the view %r' % (record.get('window_outside_view'),))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'media-reference', 'output']:
        p.add_argument('--' + n, required=True)
    p.add_argument('--angle', help='angle-windows-build.py output: adds the GPU pass (ANDRODOS_GPU=warp) and makes the default pass prove the CPU fallback')
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine = Path(a.engine).resolve()
    native = Path(a.native_build).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    require((native / 'runtime/AndroDosFrameworkResources.dll').exists() and (native / 'runtime/libmedia_jni.so').exists(),
            'The player needs the resource provider with the media host (hwui_probe)')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    player_dir = fixture / 'player'
    player_report = json.loads((player_dir / 'report.json').read_text())
    apk = player_dir / 'media-player-fixture.apk'
    require(player_report['official_apk_v2_verified'] and player_report['apk']['sha256'] == sha(apk), 'Changed signed media player fixture APK')
    source = ROOT / 'samples/art-media-player'
    require(sorted(player_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']),
            'Changed media player fixture sources')
    lock = json.loads((ROOT / 'art/framework/media-video-fixture.lock.json').read_text())
    require(player_report['clip'] == next(r for r in lock['files'] if r['file'] == CLIP), 'The fixture\'s clip is not the pinned one')
    reference_dir = Path(a.media_reference).resolve()
    reference_report = json.loads((reference_dir / 'report.json').read_text())
    require(reference_report.get('target') == 'linux' and reference_report.get('reference_sha256') == sha(reference_dir / 'reference.json'), 'Changed media reference')
    reference = json.loads((reference_dir / 'reference.json').read_text())
    audio = reference['files'][CLIP + '#audio']
    video = reference['files'][CLIP]
    require(video.get('frames') == len(FRAME_US) and video.get('first_us') == FRAME_US[0] and video.get('last_us') == FRAME_US[-1],
            'The clip\'s presentation times are not the reference decode\'s: %r' % {k: video.get(k) for k in ('frames', 'first_us', 'last_us')})
    require((reference.get('player') or {}).get('audio_sha256') == audio['sha256'], 'The Linux MediaPlayer reference did not play the decoded sound')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture_apk_sha256': player_report['apk']['sha256'], 'clip': player_report['clip'], 'reference_audio': audio,
              'linux_player_reference': reference.get('player'), 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        if a.angle:
            result['angle'] = apps.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        else:
            require(not (native / 'runtime/libEGL.dll').exists() and not (native / 'runtime/libGLESv2.dll').exists(), 'Unverified ANGLE in runtime bundle')
        save()
        for mode in (['cpu', 'gpu'] if a.angle else ['cpu']):
            record = run(mode, engine, native / 'runtime', apk, framework, out, ui, bool(a.angle))
            check(record, audio, result['failures'])
            result['runs'].append(record)
            save()
            print(json.dumps({'run': mode, 'failures': [f for f in result['failures'] if f.startswith('player-' + mode)]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == (2 if a.angle else 1)
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        if a.angle:
            for name in ['libEGL.dll', 'libGLESv2.dll']:
                (native / 'runtime' / name).unlink(missing_ok=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'MediaPlayer gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
