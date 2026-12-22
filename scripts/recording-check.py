"""What is in the videos an app recorded (scripts/recording-windows-tests.py),
read by nothing of AndroDos: container() is a reader of MP4's boxes in plain
Python, used on Windows by the gate; the command line decodes every file with
ffmpeg on Linux and compares pictures and sound with the engine's test sources
(engine/src/camera_frame.h test_picture, microphone_protocol.h tone).

The test camera's black square moves 8 pixels with every picture, 30 a second:
the place of the square is the time the camera made the picture, which must be
the time the file says, whatever pictures are missing. For a fifth of every
second the quarters are grey while the tone is silent: both must be at the same
time in the file.
"""
import argparse, array, json, math, struct, subprocess
from pathlib import Path

CAMERA_FPS = 30
TONE_HERTZ, TONE_LEVEL = 1000, 8192
GREEN, RED, WHITE, BLUE = (0, 255, 0), (255, 0, 0), (255, 255, 255), (0, 0, 255)
QUARTERS = (RED, GREEN, BLUE, WHITE)
# The files of samples/art-recorder: what each must be. seconds: the least and the
# most; camera: the size the camera gave its pictures in; pause: what was cut out
# (seconds, least and most); speed: how much faster than life it shows.
MOVIES = {
    'painted.mp4': {'size': (640, 480), 'seconds': (1.7, 3.5), 'sound': False, 'camera': None},
    'legacy.mp4': {'size': (720, 480), 'seconds': (3.4, 7), 'sound': True, 'camera': (720, 480), 'rotation': 90},
    'own.3gp': {'size': (640, 480), 'seconds': (1.8, 5), 'sound': False, 'camera': (640, 480)},
    'modern.mp4': {'size': (1280, 720), 'seconds': (4, 8), 'sound': True, 'camera': (1280, 720), 'pause': (1, 3)},
    'persistent1.mp4': {'size': (640, 480), 'seconds': (1.5, 4.5), 'sound': False, 'camera': (640, 480)},
    'persistent2.mp4': {'size': (640, 480), 'seconds': (1.5, 4.5), 'sound': False, 'camera': (640, 480)},
    'limit.mp4': {'size': (320, 240), 'seconds': (1.7, 2.2), 'sound': True, 'camera': (320, 240)},
    'lapse.mp4': {'size': (720, 480), 'seconds': (0.9, 2.5), 'sound': False, 'camera': (720, 480), 'speed': 3},
    'drawn.mp4': {'size': (640, 480), 'seconds': (3.4, 7), 'sound': True, 'camera': (640, 480)},
    'kept.mp4': {'size': (640, 480), 'seconds': (3.4, 7), 'sound': True, 'camera': (640, 480)},
    'buffers.mp4': {'size': (320, 240), 'seconds': (1.8, 5), 'sound': False, 'camera': (320, 240)},
}
WITHOUT_DEVICES = ['painted.mp4']


def boxes(data, start, end):
    at = start
    while at + 8 <= end:
        size, kind = struct.unpack('>I4s', data[at:at + 8])
        head = 8
        if size == 1:
            size, head = struct.unpack('>Q', data[at + 8:at + 16])[0], 16
        elif size == 0:
            size = end - at
        if size < head or at + size > end:
            raise ValueError('a broken %r box at %d' % (kind, at))
        yield kind.decode('latin-1'), at + head, at + size
        at += size


def find(data, start, end, *path):
    for kind, a, b in boxes(data, start, end):
        if kind == path[0]:
            return (a, b) if len(path) == 1 else find(data, a, b, *path[1:])
    raise ValueError('no %s box' % path[0])


def container(path):
    """The tracks of an MP4 or 3GP file: kind, codec, size, turn, times in seconds."""
    data = Path(path).read_bytes()
    top = {kind: (a, b) for kind, a, b in boxes(data, 0, len(data))}
    if not {'ftyp', 'moov', 'mdat'} <= set(top):
        raise ValueError('boxes %r' % sorted(top))
    result = {'bytes': len(data), 'brand': data[top['ftyp'][0]:top['ftyp'][0] + 4].decode('latin-1'), 'tracks': []}
    for kind, a, b in boxes(data, *top['moov']):
        if kind != 'trak':
            continue
        table = lambda *names: find(data, a, b, 'mdia', 'minf', 'stbl', *names)
        u32 = lambda at: struct.unpack('>I', data[at:at + 4])[0]
        tkhd = find(data, a, b, 'tkhd')[0]
        matrix = struct.unpack('>9i', data[tkhd + 40 + (12 if data[tkhd] else 0):][:36])
        mdhd = find(data, a, b, 'mdia', 'mdhd')[0]
        scale = u32(mdhd + (20 if data[mdhd] else 12))
        hdlr = find(data, a, b, 'mdia', 'hdlr')[0]
        stsd = table('stsd')[0]
        entry = stsd + 8
        track = {'handler': data[hdlr + 8:hdlr + 12].decode('latin-1'), 'codec': data[entry + 4:entry + 8].decode('latin-1')}
        stts = table('stts')[0]
        times, now = [], 0
        for i in range(u32(stts + 4)):
            count, delta = u32(stts + 8 + i * 8), u32(stts + 12 + i * 8)
            for _ in range(count):
                times.append(now / scale)
                now += delta
        # The edit list: how much later than the movie the track starts.
        start = 0.0
        try:
            elst = find(data, a, b, 'edts', 'elst')[0]
            mvhd = find(data, *top['moov'], 'mvhd')[0]
            movie_scale = u32(mvhd + (20 if data[mvhd] else 12))
            wide = data[elst] == 1
            for i in range(u32(elst + 4)):
                row = elst + 8 + i * (20 if wide else 12)
                length, media = struct.unpack('>Qq' if wide else '>Ii', data[row:row + (16 if wide else 8)])
                if media >= 0:
                    start -= media / scale
                    break
                start += length / movie_scale
        except ValueError:
            pass
        stsz = table('stsz')[0]
        track.update(samples=u32(stsz + 8), seconds=round(now / scale, 4), start=round(start, 4), times=[round(t + start, 5) for t in times])
        if len(times) != track['samples']:
            raise ValueError('%d times for %d samples' % (len(times), track['samples']))
        if track['handler'] == 'vide':
            track['size'] = struct.unpack('>HH', data[entry + 32:entry + 36])
            track['rotation'] = {(1, 0): 0, (0, 1): 90, (-1, 0): 180, (0, -1): 270}.get((matrix[0] >> 16, matrix[1] >> 16))
            try:
                stss = table('stss')[0]
                track['keys'] = [u32(stss + 8 + i * 4) for i in range(u32(stss + 4))]
            except ValueError:
                track['keys'] = list(range(1, track['samples'] + 1))
        result['tracks'].append(track)
    return result


def container_faults(name, found):
    """What the container has against the table, as a list of sentences."""
    want, faults = MOVIES[name], []
    kinds = sorted(t['handler'] for t in found['tracks'])
    if kinds != (['soun', 'vide'] if want['sound'] else ['vide']):
        return ['tracks %r' % kinds]
    video = next(t for t in found['tracks'] if t['handler'] == 'vide')
    if video['codec'] != 'avc1' or tuple(video['size']) != want['size'] or video['rotation'] != want.get('rotation', 0):
        faults.append('%s %r turned %r' % (video['codec'], video['size'], video['rotation']))
    if not video['keys'] or video['keys'][0] != 1:
        faults.append('the first picture is no key picture: %r' % video['keys'][:3])
    if not want['seconds'][0] <= video['seconds'] <= want['seconds'][1]:
        faults.append('%.2f seconds of pictures' % video['seconds'])
    if any(b <= a for a, b in zip(video['times'], video['times'][1:])):
        faults.append('pictures not in the order of time')
    if video['samples'] < 10 * video['seconds']:
        faults.append('only %d pictures in %.2f seconds' % (video['samples'], video['seconds']))
    if want['sound']:
        sound = next(t for t in found['tracks'] if t['handler'] == 'soun')
        if sound['codec'] != 'mp4a':
            faults.append('sound: %s' % sound['codec'])
        if abs(sound['start'] + sound['seconds'] - video['start'] - video['seconds']) > 0.4 or abs(sound['start'] - video['start']) > 0.4:
            faults.append('sound of %.2f from %.2f, pictures of %.2f from %.2f' % (sound['seconds'], sound['start'], video['seconds'], video['start']))
    return faults


# ---- Decoded, with ffmpeg.

def frames(path, width, height):
    """Every picture: (time, the quarters' colours, where the square starts or None)."""
    listed = json.loads(subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'frame=best_effort_timestamp_time', '-of', 'json', str(path)],
                                       capture_output=True, text=True, check=True, timeout=300).stdout)['frames']
    times = [float(f['best_effort_timestamp_time']) for f in listed]
    decoder = subprocess.Popen(['ffmpeg', '-v', 'error', '-xerror', '-noautorotate', '-i', str(path), '-map', '0:v:0', '-fps_mode', 'passthrough', '-vf', 'setpts=N/(25*TB)', '-f', 'rawvideo',
                                '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    size, out = width * height * 3, []
    while True:
        picture = decoder.stdout.read(size)
        if len(picture) < size:
            break
        at = lambda x, y: tuple(picture[(y * width + x) * 3:][:3])
        colours = [at(width * x // 4, height * y // 4) for y in (1, 3) for x in (1, 3)]
        # Dark both just above and just below the middle line, where the quarters meet.
        gap = height // 40
        dark = [all(max(at(x, y)) < 70 for y in (height // 2 - gap, height // 2 + gap)) for x in range(width)]
        starts = [x for x in range(width) if dark[x] and (x == 0 or not dark[x - 1])]
        longest = max(starts, key=lambda x: next((i for i in range(x, width) if not dark[i]), width) - x, default=None)
        out.append((colours, longest))
    errors = decoder.stderr.read().decode(errors='replace')
    if decoder.wait(60) or errors.strip():
        raise ValueError('ffmpeg: %s' % errors.strip()[:300])
    if len(out) != len(times):
        raise ValueError('%d pictures, %d times' % (len(out), len(times)))
    return [(t, *rest) for t, rest in zip(times, out)]


def near(colour, want, within=45):
    return all(abs(a - b) <= within for a, b in zip(colour, want))


def runs(flags):
    """[(first, one after the last)] of what is true."""
    out, start = [], None
    for i, flag in enumerate([*flags, False]):
        if flag and start is None:
            start = i
        elif not flag and start is not None:
            out.append((start, i))
            start = None
    return out


def sound_rests(path, record, faults):
    """The tone of the file; the times its silences start and end."""
    rate = 48000
    first = json.loads(subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'a:0', '-show_entries', 'packet=pts_time', '-of', 'json', str(path)],
                                      capture_output=True, text=True, check=True, timeout=120).stdout)['packets'][0]['pts_time']
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-xerror', '-i', str(path), '-map', '0:a:0', '-ac', '1', '-ar', str(rate), '-f', 's16le', '-'],
                         capture_output=True, check=True, timeout=300).stdout
    samples = array.array('h', raw[:len(raw) // 2 * 2])
    window = rate // 200  # five periods of the tone
    turn = [(math.cos(2 * math.pi * TONE_HERTZ * i / rate), math.sin(2 * math.pi * TONE_HERTZ * i / rate)) for i in range(window)]
    levels, pure, tones = [], 0, 0
    for at in range(0, len(samples) - window, window):
        part = samples[at:at + window]
        level = math.sqrt(sum(v * v for v in part) / window) * math.sqrt(2)
        levels.append(level)
        if abs(level - TONE_LEVEL) < TONE_LEVEL * 0.2:
            c, s = (sum(v * t[i] for v, t in zip(part, turn)) * 2 / window for i in (0, 1))
            tones += 1
            pure += math.hypot(c, s) > level * 0.9
    record['sound'] = {'start': float(first), 'seconds': round(len(samples) / rate, 3), 'tone_windows': tones, 'pure': pure, 'windows': len(levels)}
    if tones < len(levels) * 0.6 or pure < tones * 0.95:
        faults.append('not the test tone: %r' % record['sound'])
    step = window / rate
    return [(float(first) + a * step, float(first) + b * step) for a, b in runs([level < TONE_LEVEL / 2 for level in levels])]


def decoded(name, path):
    want, record, faults = MOVIES[name], {}, []
    width, height = want['size']
    pictures = frames(path, width, height)
    grey = [all(near(c, (128, 128, 128), 30) for c in colours) for _, colours, _ in pictures]
    right = [all(near(c, q) for c, q in zip(colours, QUARTERS)) for _, colours, _ in pictures]
    wrong = [i for i in range(len(pictures)) if not grey[i] and not right[i]]
    record.update(pictures=len(pictures), seconds=round(pictures[-1][0] - pictures[0][0], 3), grey=sum(grey), first=pictures[0][0])
    if wrong or not any(right):
        faults.append('%d pictures are not the test picture, the first at %d: %r' % (len(wrong), wrong[0] if wrong else -1, pictures[wrong[0] if wrong else 0][1]))
    if any(grey) != (want['camera'] is not None):
        faults.append('%d grey pictures' % sum(grey))
    # The square: the time that went by for the camera, against the file's.
    camera_width, camera_height = want['camera'] or want['size']
    scale = width / camera_width
    around = camera_width - camera_height // 8 // 2 * 2 if want['camera'] else 1 << 20
    speed, passed, off, jump = want.get('speed', 1), 0.0, 0.0, 0.0
    if any(x is None for _, _, x in pictures):
        faults.append('no square in a picture')
    else:
        for (t0, _, x0), (t1, _, x1) in zip(pictures, pictures[1:]):
            moved = round((x1 - x0) / scale / 2) * 2 % around  # the square starts at even places
            went = moved / 8 / CAMERA_FPS
            passed += went
            if want.get('pause') and went - (t1 - t0) > 0.5:
                jump += went - (t1 - t0)
            else:
                off = max(off, abs(passed - jump - (t1 - pictures[0][0]) * speed))
        record.update(moved_seconds=round(passed, 3), most_off=round(off, 3), jump=round(jump, 3))
        if off > 0.07 * speed:
            faults.append('pictures are up to %.3f s away from their time' % off)
        if passed < want['seconds'][0] * 0.8 * speed:
            faults.append('the square moved for %.2f s only' % passed)
        if want.get('pause') and not want['pause'][0] <= jump <= want['pause'][1]:
            faults.append('the pause cut out %.2f s' % jump)
    if want['sound']:
        silences = [r for r in sound_rests(path, record, faults) if 0.12 < r[1] - r[0] < 0.3]
        greys = [(pictures[a][0], pictures[b][0]) for a, b in runs(grey) if a > 0 and b < len(pictures)]
        pairs = []
        for start, end in greys:
            if not 0.12 < end - start < 0.3:
                continue  # cut by a pause, or a picture of its edge is missing
            best = min(silences, key=lambda r: abs(r[0] + r[1] - start - end), default=None)
            if best and abs(best[0] + best[1] - start - end) < 1:
                pairs.append(round((best[0] + best[1] - start - end) / 2, 3))
        record['sound_after_picture'] = pairs
        least = 1 if want['seconds'][0] < 3 else 2
        if len(pairs) < least or any(abs(p) > 0.1 for p in pairs):
            faults.append('sound and pictures: %r (seconds, silences %r, grey %r)' % (pairs, silences[:4], greys[:4]))
    return record, faults


def withdrawn(name, path):
    """A recording during which the user took both decisions back: right, then black and silent to its end."""
    width, height = MOVIES[name]['size']
    pictures, faults = frames(path, width, height), []
    black = [all(max(c) < 40 for c in colours) for _, colours, _ in pictures]
    first = black.index(True) if True in black else len(black)
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-xerror', '-i', str(path), '-map', '0:a:0', '-ac', '1', '-ar', '48000', '-f', 's16le', '-'],
                         capture_output=True, check=True, timeout=300).stdout
    samples = array.array('h', raw[:len(raw) // 2 * 2])
    levels = [max(map(abs, samples[at:at + 12000])) for at in range(0, len(samples) - 12000, 12000)]  # quarters of a second, longer than a rest
    record = {'pictures': len(pictures), 'black_from': first, 'levels': levels, 'last': max(map(abs, samples[-12000:]))}
    if first < 5 or len(pictures) - first < 5 or not all(black[first:]):
        faults.append('%d pictures, black from %d, %d black' % (len(pictures), first, sum(black)))
    if levels[0] < TONE_LEVEL / 2 or record['last'] > 100:
        faults.append('the sound: %r' % record)
    return record, faults


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--recordings', required=True, help='the gate\'s output folder: a folder of files for every run')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    folder = Path(a.recordings).resolve()
    gate = json.loads((folder / 'report.json').read_text(encoding='utf-8'))
    report = {'passed': False, 'gate_passed': gate['passed'], 'files': {}, 'failures': []}
    for run in gate['runs']:
        for name in run['movies']:
            key = run['run'] + '/' + name
            try:
                path = folder / run['run'] / name
                row, faults = (withdrawn if run['run'] == 'withdrawn' else decoded)(name, path)
                faults = container_faults(name, container(path)) + faults
            except Exception as error:
                row, faults = {}, ['%s: %s' % (type(error).__name__, error)]
            report['files'][key] = {**row, 'faults': faults}
            report['failures'] += [key + ': ' + f for f in faults]
            print(json.dumps({'file': key, **report['files'][key]}), flush=True)
    if not gate['passed']:
        report['failures'].append('the gate on Windows did not pass')
    if not report['files']:
        report['failures'].append('no recording to check')
    report['passed'] = not report['failures']
    Path(a.output).write_text(json.dumps(report, indent=2) + '\n')
    if not report['passed']:
        raise SystemExit('Recordings:\n' + '\n'.join(report['failures']))


if __name__ == '__main__':
    main()
