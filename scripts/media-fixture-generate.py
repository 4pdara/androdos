"""Generate the media fixture's test sounds (samples/art-resource/assets/media).

The sound is synthesized here with integer arithmetic only (no recording, no
third-party material): a chord of three triangle waves with a slow amplitude
ramp, 1 s, stereo (the right channel is the left one delayed and inverted at
half level). It is written as 16-bit PCM and encoded with FFmpeg's encoders:
AAC-LC in MP4 (aac), MP3 (libmp3lame), Vorbis in Ogg (libvorbis), Opus in
Ogg (libopus), FLAC (flac, native and in MP4) and WAV (pcm_s16le). The encoded files are
committed with their SHA-256 in art/framework/media-fixture.lock.json; the
decoders under test never see the PCM source, so this script documents how
the files were made and is not run by CI (encoder versions would change the
bytes). Decoded PCM is checked bit for bit against the same original
decoders built for Linux (scripts/media-codec-build.py --target linux).
"""
import argparse, hashlib, json, struct, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUTS = [
    # (file, ffmpeg output options, sample rate of the source PCM)
    ('tone-aac.m4a', ['-c:a', 'aac', '-b:a', '128k', '-movflags', '+faststart'], 48000),
    ('tone-mp3.mp3', ['-c:a', 'libmp3lame', '-b:a', '128k', '-id3v2_version', '0', '-write_xing', '1'], 44100),
    ('tone-vorbis.ogg', ['-c:a', 'libvorbis', '-q:a', '4'], 44100),
    ('tone-opus.ogg', ['-c:a', 'libopus', '-b:a', '96k'], 48000),
    ('tone-flac.flac', ['-c:a', 'flac', '-compression_level', '5'], 44100),
    # FLAC in MP4: the mp4 extractor hands FLAC frames to c2.android.flac.decoder
    # (the FLAC extractor decodes .flac files itself and gives raw PCM).
    ('tone-flac.mp4', ['-c:a', 'flac', '-compression_level', '5', '-strict', '-2'], 44100),
    ('tone-pcm.wav', ['-c:a', 'pcm_s16le'], 44100),
]


def triangle(phase, period):
    """Integer triangle wave in [-period/2, period/2]."""
    p = phase % period
    return (p if p < period // 2 else period - p) * 2 - period // 2


def pcm(rate, seconds=1):
    frames = rate * seconds
    out = bytearray()
    history = [0] * 37
    for i in range(frames):
        ramp = min(i, frames - i, rate // 10) * 1024 // (rate // 10)
        # 220, 277 and 330 Hz (A minor chord), integer periods at this rate.
        value = (triangle(i * 220, rate) * 9000 // (rate // 2) + triangle(i * 277, rate) * 7000 // (rate // 2) +
                 triangle(i * 330, rate) * 5000 // (rate // 2))
        left = value * ramp // 1024
        right = -history[i % 37] // 2
        history[i % 37] = left
        out += struct.pack('<hh', left, right)
    return bytes(out)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', default=str(ROOT / 'samples/art-resource/assets/media'))
    p.add_argument('--ffmpeg', default='ffmpeg')
    a = p.parse_args()
    out = Path(a.output); out.mkdir(parents=True, exist_ok=True)
    version = subprocess.run([a.ffmpeg, '-version'], capture_output=True, text=True, check=True).stdout.splitlines()[0]
    rows = []
    with tempfile.TemporaryDirectory() as temporary:
        for name, options, rate in OUTPUTS:
            raw = Path(temporary) / ('source-%d.raw' % rate)
            if not raw.exists(): raw.write_bytes(pcm(rate))
            target = out / name
            cmd = [a.ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-f', 's16le', '-ar', str(rate), '-ac', '2', '-i', str(raw),
                   '-map_metadata', '-1', '-fflags', '+bitexact', '-flags:a', '+bitexact', *options, str(target)]
            subprocess.run(cmd, check=True)
            rows.append({'file': name, 'bytes': target.stat().st_size, 'sha256': hashlib.sha256(target.read_bytes()).hexdigest(),
                         'source_pcm_sha256': hashlib.sha256(raw.read_bytes()).hexdigest(), 'source_rate': rate,
                         'encoder_options': options})
    print(json.dumps({'encoder': version, 'files': rows}, indent=2))


if __name__ == '__main__':
    main()
