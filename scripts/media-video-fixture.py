"""Generate the video fixtures of media host milestone 3 (art/framework/MEDIA-HOST.md).

The pictures are synthesized here with integer arithmetic only, straight in
YUV 4:2:0 (no recording, no third-party material): 30 frames of 320x240 at
30 frames per second. Every frame has
  - a flat patch of one colour at (16,16)-(112,80), the same in every frame
    (the pixel sampled from the rendered frame),
  - a flat grey patch at (208,16)-(304,80) whose level is 16 + 7 * frame
    (which frame is shown),
  - a white 32x32 square moving 8 pixels to the right per frame,
  - a horizontal luma ramp that moves with the frame number.
The sound of the AVC file is the milestone 2 test chord
(scripts/media-fixture-generate.py, 1 s, stereo, 48 kHz).

The FFmpeg build is pinned: the CI's Linux job runs this script with the
distribution's FFmpeg, requires its version line to be the one in
art/framework/media-video-fixture.lock.json and every file to have the pinned
SHA-256 (--check), so the files the tests use are reproduced from source in
every run. Encoders run single-threaded with bit-exact flags.

Files: clip-avc.mp4 (H.264 High profile with B-frames + AAC-LC),
clip-vp8.webm (VP8), clip-vp9.webm (VP9 profile 0), clip-av1.mp4 (AV1
main profile, libaom).
"""
import argparse, hashlib, importlib.util, json, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / 'art/framework/media-video-fixture.lock.json'
WIDTH, HEIGHT, FRAMES, RATE = 320, 240, 30, 30
# (Y, U, V) of the constant patch: a saturated red in BT.601 limited range.
PATCH = (81, 90, 240)
PATCH_RECT = (16, 16, 112, 80)
GREY_RECT = (208, 16, 304, 80)

OUTPUTS = [
    # (file, video encoder options, audio)
    ('clip-avc.mp4', ['-c:v', 'libx264', '-profile:v', 'high', '-preset', 'medium', '-bf', '2', '-g', '15', '-crf', '20',
                      '-x264-params', 'threads=1:lookahead-threads=1:sliced-threads=0', '-movflags', '+faststart'], 'aac'),
    ('clip-vp8.webm', ['-c:v', 'libvpx', '-deadline', 'good', '-cpu-used', '4', '-b:v', '600k', '-g', '15', '-auto-alt-ref', '0'], None),
    ('clip-vp9.webm', ['-c:v', 'libvpx-vp9', '-deadline', 'good', '-cpu-used', '4', '-b:v', '500k', '-g', '15', '-row-mt', '0',
                       '-tile-columns', '0', '-frame-parallel', '0', '-auto-alt-ref', '1', '-lag-in-frames', '8'], None),
    ('clip-av1.mp4', ['-c:v', 'libaom-av1', '-cpu-used', '8', '-b:v', '400k', '-g', '15', '-row-mt', '0', '-tiles', '1x1',
                      '-lag-in-frames', '8'], None),
]
# The AAC encoder is FFmpeg's own (integer-exact across CPUs); libopus picks
# SIMD paths by CPU and gave a different encode on a CI runner, so no Opus.
AUDIO = {'aac': ['-c:a', 'aac', '-b:a', '128k']}


def frame(index):
    """One I420 frame (Y, then U, then V; no padding)."""
    y = bytearray(WIDTH * HEIGHT)
    for row in range(HEIGHT):
        base = row * WIDTH
        for col in range(WIDTH):
            y[base + col] = 32 + ((col + 4 * index) % 160)
    def fill(rect, value, plane, width, scale):
        x0, y0, x1, y1 = (v // scale for v in rect)
        for row in range(y0, y1):
            plane[row * width + x0:row * width + x1] = bytes([value]) * (x1 - x0)
    fill(PATCH_RECT, PATCH[0], y, WIDTH, 1)
    fill(GREY_RECT, 16 + 7 * index, y, WIDTH, 1)
    square = (8 * index, 120, 8 * index + 32, 152)
    fill(square, 235, y, WIDTH, 1)
    cw, ch = WIDTH // 2, HEIGHT // 2
    u = bytearray([128]) * (cw * ch)
    v = bytearray([128]) * (cw * ch)
    fill(PATCH_RECT, PATCH[1], u, cw, 2)
    fill(PATCH_RECT, PATCH[2], v, cw, 2)
    return bytes(y + u + v)


def chord():
    spec = importlib.util.spec_from_file_location('media_fixture', ROOT / 'scripts/media-fixture-generate.py')
    module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
    return module.pcm(48000)


def generate(out, ffmpeg):
    out.mkdir(parents=True, exist_ok=True)
    version = subprocess.run([ffmpeg, '-version'], capture_output=True, text=True, check=True).stdout.splitlines()[0]
    rows = []
    with tempfile.TemporaryDirectory() as temporary:
        video = Path(temporary) / 'frames.yuv'
        video.write_bytes(b''.join(frame(i) for i in range(FRAMES)))
        audio = Path(temporary) / 'chord.raw'
        audio.write_bytes(chord())
        for name, options, sound in OUTPUTS:
            target = out / name
            cmd = [ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-threads', '1',
                   '-f', 'rawvideo', '-pix_fmt', 'yuv420p', '-s', '%dx%d' % (WIDTH, HEIGHT), '-r', str(RATE), '-i', str(video)]
            if sound:
                cmd += ['-f', 's16le', '-ar', '48000', '-ac', '2', '-i', str(audio)]
            cmd += ['-map_metadata', '-1', '-fflags', '+bitexact', '-flags:v', '+bitexact', '-flags:a', '+bitexact',
                    '-pix_fmt', 'yuv420p', *options]
            cmd += [*AUDIO[sound], '-shortest'] if sound else ['-an']
            cmd.append(str(target))
            subprocess.run(cmd, check=True)
            rows.append({'file': name, 'bytes': target.stat().st_size, 'sha256': hashlib.sha256(target.read_bytes()).hexdigest(),
                         'video_options': options, 'audio': sound})
        source = {'width': WIDTH, 'height': HEIGHT, 'frames': FRAMES, 'frame_rate': RATE,
                  'yuv420p_sha256': hashlib.sha256(video.read_bytes()).hexdigest(),
                  'audio_pcm_sha256': hashlib.sha256(audio.read_bytes()).hexdigest(),
                  'patch_yuv': list(PATCH), 'patch_rect': list(PATCH_RECT), 'grey_rect': list(GREY_RECT)}
    return {'encoder': version, 'source': source, 'files': rows}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    p.add_argument('--ffmpeg', default='ffmpeg')
    p.add_argument('--check', action='store_true', help='Require the pinned FFmpeg version and file hashes')
    p.add_argument('--write-lock', action='store_true', help='Record this generation as the pin (maintainers only)')
    a = p.parse_args()
    result = generate(Path(a.output), a.ffmpeg)
    if a.write_lock:
        LOCK.write_text(json.dumps({'schema': 1, 'purpose': 'Video fixtures of media milestone 3, generated by '
                                    'scripts/media-video-fixture.py from synthesized frames and the milestone 2 chord; '
                                    'licence-clean: no recorded or third-party material.', **result}, indent=2) + '\n')
    if a.check:
        lock = json.loads(LOCK.read_text())
        problems = []
        if result['encoder'] != lock['encoder']:
            problems.append('FFmpeg %r is not the pinned %r' % (result['encoder'], lock['encoder']))
        if result['source'] != lock['source']:
            problems.append('synthesized source differs: %r' % result['source'])
        pinned = {row['file']: row for row in lock['files']}
        for row in result['files']:
            want = pinned.get(row['file'])
            if not want or want['sha256'] != row['sha256'] or want['bytes'] != row['bytes']:
                problems.append('%s: %d bytes %s, pinned %r' % (row['file'], row['bytes'], row['sha256'], want))
        if sorted(pinned) != sorted(r['file'] for r in result['files']):
            problems.append('pinned files differ')
        if problems:
            print(json.dumps({'reproduced': False, 'problems': problems}, indent=2))
            sys.exit(1)
    print(json.dumps({'reproduced': bool(a.check), 'files': {r['file']: r['sha256'] for r in result['files']}}, indent=2))


if __name__ == '__main__':
    main()
