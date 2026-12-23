"""Build Android's original audio and video decoding stack for Windows x64 (and Linux, for reference).

Media host milestone 2 (art/framework/MEDIA-HOST.md): the original Codec2
software audio decoders (c2.android.aac/mp3/opus/vorbis/flac/raw.decoder with
libFraunhoferAAC, libstagefright_mp3dec, libopus, libvorbisidec, libFLAC and
libstagefright_flacdec), the Codec2 core, vndk and platform component store,
libstagefright_foundation, the NDK media format, the original extractors
(mp4, ogg, mp3, wav, flac, aac) and the libstagefright extractor front end
(NuMediaExtractor, MediaExtractorFactory, Utils), from the tree-locked snapshot
of art/framework/media-codec-inputs.lock.json. Source lists and flags are read
from the original Android.bp files (scripts/android_bp.py).

Milestone 3 adds the Codec2 software video decoders (c2.android.avc, vp8,
vp9 and av1 decoders over libavc, libvpx and libgav1), the Matroska/WebM
extractor (libwebm's parser), and MediaMuxer with its MPEG-4, WebM and Ogg
writers (libogg) and its JNI; the reference tool also decodes video (the
pictures' SHA-256, checked against FFmpeg's own decoders with --ffmpeg) and
remuxes clips through MediaMuxer.

Original code is compiled unchanged. Host code (art/framework/windows/mediacodec)
stands in only for what is a service, a HAL or the kernel on Android: the
component libraries' dlopen (a table of the linked factories), the dma-buf heap
behind the linear allocator, gralloc, sync fences, bufferpool, system
properties and aconfig flag storage.

--target windows compiles with the core build's clang/MinGW flags into
libAndroDosMediaCodec.a. --target linux compiles the same units with the
host clang and links media-codec-reference, which decodes media files through
the same extractors and components and prints the SHA-256 of the PCM: the
bit-exactness reference for the Windows product runs. A build is not runtime
proof.
"""
import argparse, concurrent.futures, glob, hashlib, importlib.util, json, math, os, re, shutil, struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('android_bp', ROOT / 'scripts/android_bp.py')
android_bp = importlib.util.module_from_spec(spec); spec.loader.exec_module(android_bp)
HOST = ROOT / 'art/framework/windows/mediacodec'


def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p): return json.loads(Path(p).read_text())
def require(v, m):
    if not v: raise ValueError(m)


AV = 'frameworks/av/media'
# The components of this milestone: (library name in C2Store.cpp, directory, sources, decoder libraries).
COMPONENTS = [
    ('libcodec2_soft_aacdec.so', 'aac', ['C2SoftAacDec.cpp', 'DrcPresModeWrap.cpp']),
    ('libcodec2_soft_mp3dec.so', 'mp3', ['C2SoftMp3Dec.cpp']),
    ('libcodec2_soft_opusdec.so', 'opus', ['C2SoftOpusDec.cpp']),
    ('libcodec2_soft_vorbisdec.so', 'vorbis', ['C2SoftVorbisDec.cpp']),
    ('libcodec2_soft_flacdec.so', 'flac', ['C2SoftFlacDec.cpp']),
    ('libcodec2_soft_rawdec.so', 'raw', ['C2SoftRawDec.cpp']),
]
# Extractor plugins: (directory, plugin library name).
# Milestone 3: the software video decoders, (library name in C2Store.cpp,
# directory, module of the component's Android.bp, sources); their cflags
# (CODECNAME, VP9, KEEP_THREADS_ACTIVE) come from that Android.bp.
VIDEO_COMPONENTS = [
    ('libcodec2_soft_avcdec.so', 'avc', 'libcodec2_soft_avcdec', ['C2SoftAvcDec.cpp']),
    ('libcodec2_soft_vp8dec.so', 'vpx', 'libcodec2_soft_vp8dec', ['C2SoftVpxDec.cpp']),
    ('libcodec2_soft_vp9dec.so', 'vpx', 'libcodec2_soft_vp9dec', ['C2SoftVpxDec.cpp']),
    ('libcodec2_soft_av1dec_gav1.so', 'gav1', 'libcodec2_soft_av1dec_gav1', ['C2SoftGav1Dec.cpp']),
]
EXTRACTORS = [('mp4', 'libmp4extractor.so'), ('ogg', 'liboggextractor.so'), ('mp3', 'libmp3extractor.so'),
              ('wav', 'libwavextractor.so'), ('flac', 'libflacextractor.so'), ('aac', 'libaacextractor.so'),
              ('mkv', 'libmkvextractor.so')]


APEX_GROUPS = {'foundation', 'codec2', 'ndk', 'audio-utils', 'stagefright', 'datasource', 'mediahelper', 'muxer'}
# Codec2 is built only for Android (its core headers select native handles
# with __ANDROID__); the extractors are built with it on the device too.
# Only these units get __ANDROID__: none of them defines or constructs the
# libutils classes whose layout depends on it (utils/Thread.h).
ANDROID_GROUPS = ('codec2', 'c2-', 'extractor', 'muxer', 'player')
PLATFORM_GROUPS = {'base', 'log', 'utils', 'cutils', 'fmt'}
# Portable decoder libraries (milestone 3): built as their own projects build
# them, without the bionic stand-ins of the prelude (libvpx sets _GNU_SOURCE
# itself before its first system header).
PORTABLE_GROUPS = {'avcdec', 'vpx', 'gav1', 'webm'}


# aconfig flag declarations whose C++ libraries the media code includes
# (cc_aconfig_library): (declarations, generated header).
ACONFIG = [
    ('frameworks/av/media/aconfig/codec_fwk.aconfig', 'android_media_codec.h'),
    ('frameworks/av/media/aconfig/mediacodec_flags.aconfig', 'com_android_media_codec_flags.h'),
    ('frameworks/av/media/module/extractors/extractor.aconfig', 'com_android_media_extractor_flags.h'),
    ('frameworks/base/media/java/android/media/tv/flags/media_tv.aconfig', 'android_media_tv_flags.h'),
    # Milestone 3: MediaMuxer's writers (MPEG4Writer, MediaMuxer).
    ('frameworks/av/camera/camera_platform.aconfig', 'com_android_internal_camera_flags.h'),
    ('frameworks/base/media/java/android/media/flags/editing.aconfig', 'com_android_media_editing_flags.h'),
    ('frameworks/base/media/jni/playback_flags.aconfig', 'com_android_media_playback_flags.h'),
]


def aconfig_header(declarations):
    """The C++ header aconfig generates for a flag package, without the
    device's flag storage: every flag reads as aconfig's value for a flag no
    release configuration sets (false), as a fixed read-only flag would be
    compiled. Same names as aconfig's code generator (namespace functions,
    provider_ object, C functions)."""
    package = re.search(r'^package:\s*"([^"]+)"', declarations, re.M).group(1)
    flags = re.findall(r'flag\s*\{[^}]*?name:\s*"([^"]+)"', declarations, re.S)
    namespace = package.replace('.', '::')
    prefix = package.replace('.', '_')
    lines = ['#pragma once', '// Generated by scripts/media-codec-build.py from %s\'s aconfig declarations.' % package,
             '// Without the device\'s aconfig storage every flag is false.', '#ifdef __cplusplus', '#include <memory>',
             'namespace %s {' % namespace, 'class flag_provider_interface {', 'public:',
             '    virtual ~flag_provider_interface() = default;']
    lines += ['    virtual bool %s() { return false; }' % f for f in flags]
    lines += ['};', 'inline std::unique_ptr<flag_provider_interface> provider_ = std::make_unique<flag_provider_interface>();']
    lines += ['inline bool %s() { return false; }' % f for f in flags]
    lines += ['}  // namespace ' + namespace, 'extern "C" {', '#endif']
    lines += ['static inline bool %s_%s(void) { return false; }' % (prefix, f) for f in flags]
    lines += ['#ifdef __cplusplus', '}', '#endif', '']
    return '\n'.join(lines)


def bp(src, path, module, target=None):
    table = android_bp.modules((src / path).read_text())
    return android_bp.merged(table, module, target=target)


def common_includes(src):
    """Header roots of the media modules (export_include_dirs and header libraries of the Android.bp files)."""
    av = src / AV
    dirs = [
        av / 'codec2/core/include', av / 'codec2/vndk/include', av / 'codec2/vndk/internal', av / 'codec2/hal/common/include',
        av / 'codec2/components/base/include', av / 'codec2/sfplugin/utils',
        av / 'module/foundation/include', av / 'module/esds/include', av / 'module/id3/include',
        av / 'module/metadatautils/include', av / 'module/codecs/mp3dec/include', av / 'module/codecs/flac/dec',
        av / 'libstagefright/include', av / 'libdatasource/include', av / 'libmedia/include', av / 'libaudioprocessing/include',
        av / 'libmediametrics/include',
        av / 'libmediahelper/include', av / 'libaudiofoundation/include', av / 'libaudioclient/include',
        av / 'ndk/include', av / 'ndk/include_platform', src / 'frameworks/av/include',
        src / 'frameworks/native/headers/media_plugin', src / 'frameworks/native/headers/media_plugin/media/openmax',
        src / 'frameworks/native/libs/nativewindow/include',
        src / 'frameworks/native/libs/nativewindow/include-private', src / 'frameworks/native/libs/nativebase/include',
        src / 'frameworks/native/libs/arect/include', src / 'frameworks/native/include',
        src / 'system/media/audio/include', src / 'system/media/audio_utils/include', src / 'system/media/camera/include', src / 'hardware/libhardware/include', src / 'hardware/libhardware/include_all',
        src / 'external/libyuv/include',
    ]
    return [d for d in dirs if d.is_dir()]


def units(src, target='windows'):
    """(unit name, source file, language, extra flags) for every original translation unit."""
    out = []
    def add(group, root, names, lang, flags, includes=()):
        for name in names:
            path = root / name
            require(path.is_file(), 'Missing original source ' + str(path))
            out.append({'name': group + '/' + name, 'path': path, 'lang': lang, 'flags': list(flags),
                        'includes': [Path(i) for i in includes]})
    def expand(root, patterns):
        names = []
        for pattern in patterns:
            if any(c in pattern for c in '*?['):
                names += sorted(str(Path(p).relative_to(root)) for p in glob.glob(str(root / pattern)))
            else:
                names.append(pattern)
        return names
    def defines(flags):
        return [f for f in flags if f.startswith(('-D', '-U', '-f', '-O', '-m')) and not f.startswith(('-fPIC', '-fvisibility', '-fexceptions'))]
    av = src / AV

    # libFraunhoferAAC: its decoder, and its encoder for MediaRecorder (player/recorder_writer.cpp).
    aac = src / 'external/aac'; m = m_aac = bp(src, 'external/aac/Android.bp', 'libFraunhoferAAC')
    # On LLP64 Windows the FDK must take its 64-bit data-model branch (LONG as
    # INT), the branch Android x86_64 and the Linux reference take; MinGW does
    # not predefine __LP64__, so the FDK units get it (no other header of
    # theirs depends on it).
    add('aac', aac, expand(aac, m['srcs']), 'c++', defines(m['cflags']) + (['-D__LP64__'] if target == 'windows' else []),
        [aac / d for d in m['export_include_dirs']])
    # libstagefright_mp3dec
    mp3 = av / 'module/codecs/mp3dec'; m = bp(src, AV + '/module/codecs/mp3dec/Android.bp', 'libstagefright_mp3dec')
    add('mp3dec', mp3, m['srcs'], 'c++', defines(m['cflags']), [mp3 / 'src', mp3 / 'include'])
    # libopus (fixed point, the x86_64 SSE/SSE4.1 sources of its Android.bp)
    opus = src / 'external/libopus'; m = bp(src, 'external/libopus/Android.bp', 'libopus')
    add('opus', opus, m['srcs'], 'c', defines(m['cflags']) + ['-mssse3', '-msse4.1'],
        [opus, opus / 'include'] + [opus / d for d in m['local_include_dirs']])
    # libvorbisidec (Tremolo, C only on x86_64)
    tremolo = src / 'external/tremolo'; m = bp(src, 'external/tremolo/Android.bp', 'libvorbisidec')
    add('tremolo', tremolo, m['srcs'], 'c', defines(m['cflags']), [tremolo, tremolo / 'Tremolo'])
    # libFLAC (decoder library; the encoder sources are part of the same module)
    flac = src / 'external/flac/src/libFLAC'; m = bp(src, 'external/flac/src/libFLAC/Android.bp', 'libFLAC')
    # FLAC__NO_DLL: libFLAC's own switch for a static library on Windows.
    add('flac', flac, m['srcs'], 'c', defines(m['cflags']) + ['-DFLAC__NO_DLL'], [flac / 'include', src / 'external/flac/include', src / 'external/flac'])
    if target == 'windows':
        # libFLAC's own Windows support (UTF-8 file names), which its Windows
        # builds compile with it; Android never builds libFLAC for Windows.
        add('flac', src / 'external/flac/src/share/win_utf8_io', ['win_utf8_io.c'], 'c', defines(m['cflags']) + ['-DFLAC__NO_DLL'],
            [flac / 'include', src / 'external/flac/include', src / 'external/flac'])
    flacdec = av / 'module/codecs/flac/dec'; m = bp(src, AV + '/module/codecs/flac/dec/Android.bp', 'libstagefright_flacdec')
    add('flacdec', flacdec, m['srcs'], 'c++', defines(m['cflags']) + ['-DFLAC__NO_DLL'], [src / 'external/flac/include'])
    # libyuv (SimpleC2Component's colour conversions; no JPEG here)
    yuv = src / 'external/libyuv'; m = bp(src, 'external/libyuv/Android.bp', 'libyuv')
    names = [s for s in m['srcs'] if not re.search(r'_(msa|neon|neon64|rvv)\.cc$|mjpeg|convert_jpeg', s)]
    add('yuv', yuv, names, 'c++', [f for f in defines(m['cflags']) if f != '-DHAVE_JPEG'], [yuv / 'include'])
    # libaudioutils: the sample-format primitives the FLAC decoder uses.
    add('audio-utils', src / 'system/media/audio_utils', ['primitives.c'], 'c', [])
    # libstagefright_foundation
    foundation = av / 'module/foundation'; m = bp(src, AV + '/module/foundation/Android.bp', 'libstagefright_foundation')
    add('foundation', foundation, m['srcs'], 'c++', defines(m['cflags']), [foundation / 'include/media/stagefright/foundation'])
    # Codec2: core, vndk (buffers, parameters, interface helpers, platform stores), soft common, sfplugin utils
    add('codec2', av / 'codec2/core', ['C2.cpp'], 'c++', [])
    vndk = av / 'codec2/vndk'
    add('codec2', vndk, ['C2Buffer.cpp', 'C2Config.cpp', 'C2Fence.cpp', 'C2Store.cpp', 'C2DmaBufAllocator.cpp',
                         'C2AllocatorIon.cpp', 'C2PlatformStorePluginLoader.cpp', 'util/C2Debug.cpp',
                         'util/C2InterfaceHelper.cpp', 'util/C2InterfaceUtils.cpp', 'util/C2ParamUtils.cpp'], 'c++', [])
    add('codec2', av / 'codec2/components/base', ['SimpleC2Component.cpp', 'SimpleC2Interface.cpp'], 'c++', [])
    add('codec2', av / 'codec2/sfplugin/utils', ['Codec2BufferUtils.cpp', 'Codec2CommonUtils.cpp', 'Codec2Mapper.cpp'], 'c++', [])
    # The components; each library's CreateCodec2Factory/DestroyCodec2Factory is
    # renamed so all of them link into one image (the host dlopen table maps
    # their library names to these symbols).
    for library, directory, names in COMPONENTS:
        tag = re.sub(r'^libcodec2_soft_|\.so$', '', library)
        add('c2-' + tag, av / 'codec2/components' / directory, names, 'c++',
            ['-DCreateCodec2Factory=AndroDosCreateCodec2Factory_' + tag, '-DDestroyCodec2Factory=AndroDosDestroyCodec2Factory_' + tag],
            [aac / d for d in bp(src, 'external/aac/Android.bp', 'libFraunhoferAAC')['export_include_dirs']] if directory == 'aac' else
            [opus / 'include'] if directory == 'opus' else [tremolo] if directory == 'vorbis' else
            [src / 'external/flac/include'] if directory == 'flac' else
            [av / 'module/codecs/mp3dec/src', av / 'module/codecs/mp3dec/include'] if directory == 'mp3' else [])
    for u in out:
        if u['name'].startswith('c2-flacdec/'): u['flags'].append('-DFLAC__NO_DLL')
    # Milestone 3: the video decoder libraries, as their Android.bp files build
    # them for x86_64. libavcdec: its SSSE3/SSE4.2 intrinsics (the x86_64
    # block: -DX86 -msse4.2, DEFAULT_ARCH=D_ARCH_X86_SSE42).
    avc = src / 'external/libavc'; m = bp(src, 'external/libavc/Android.bp', 'libavcdec')
    add('avcdec', avc, m['srcs'], 'c', defines(m['cflags']), [avc / d for d in m['export_include_dirs'] + m.get('local_include_dirs', [])])
    # libvpx (decoders and the encoders' shared code, as one library): the
    # generic C configuration of its Android.bp (config/generic, the riscv64
    # build). The x86_64 build adds yasm assembly; the C build decodes the
    # same pictures (VP8/VP9 decoding is exact), without a host assembler.
    vpx = src / 'external/libvpx'
    m = android_bp.merged(android_bp.modules((vpx / 'Android.bp').read_text()), 'libvpx', arch='riscv64')
    add('vpx', vpx, m['srcs'], 'c', defines(m.get('cflags', [])), [vpx, vpx / 'config/generic'])
    # libgav1 (AV1): its sources and flags; the SSE4.1/AVX2 units select
    # themselves at run time from the CPU (libgav1's dsp init).
    gav1 = src / 'external/libgav1'; m = bp(src, 'external/libgav1/Android.bp', 'libgav1')
    add('gav1', gav1, m['srcs'], 'c++', defines(m['cflags']), [gav1 / d for d in m['export_include_dirs']] + [gav1])
    for library, directory, module, names in VIDEO_COMPONENTS:
        tag = re.sub(r'^libcodec2_soft_|\.so$', '', library)
        m = bp(src, AV + '/codec2/components/' + directory + '/Android.bp', module)
        # One image holds what are separate libraries on Android: the external
        # names two of them define alike are renamed per library (the VP8 and
        # VP9 decoders are one class built twice; the VPX and AV1 components
        # each define a non-static fillEmptyWork).
        renames = ['-DfillEmptyWork=AndroDosFillEmptyWork_' + tag]
        if directory == 'vpx':
            # Their inline factory class too: two definitions of one inline class would leave one of them in the image.
            renames += ['-DC2SoftVpxDec=AndroDosC2Soft%sDec' % tag[:3].capitalize(), '-DC2SoftVpxFactory=AndroDosC2Soft%sFactory' % tag[:3].capitalize()]
        add('c2-' + tag, av / 'codec2/components' / directory, names, 'c++',
            defines(m.get('cflags', [])) + renames + ['-DCreateCodec2Factory=AndroDosCreateCodec2Factory_' + tag,
                                                      '-DDestroyCodec2Factory=AndroDosDestroyCodec2Factory_' + tag],
            {'avc': [avc / 'common', avc / 'decoder'], 'vpx': [vpx, vpx / 'config/generic'],
             'gav1': [gav1 / 'src', gav1]}[directory])
    if target == 'windows':
        # memalign()/free() of C2SoftAvcDec.cpp as the CRT's aligned pair (win32/aligned_memory.h).
        for u in out:
            if u['name'] == 'c2-avcdec/C2SoftAvcDec.cpp': u['flags'] += ['-include', str(HOST / 'win32/aligned_memory.h')]
    # libwebm's Matroska parser (the mkv extractor links it statically).
    webm = src / 'external/libwebm'
    add('webm', webm, bp(src, 'external/libwebm/Android.bp', 'libwebm_mkvparser')['srcs'], 'c++', [], [webm])
    # Extractors and the libraries they link statically.
    add('extractor-support', av / 'module/esds', ['ESDS.cpp'], 'c++', [])
    add('extractor-support', av / 'module/id3', ['ID3.cpp'], 'c++', [])
    add('extractor-support', av / 'module/metadatautils', ['MetaDataUtils.cpp'], 'c++', [])
    # libstagefright_foundation_colorutils_ndk (the mkv extractor's colour aspects through AMediaFormat).
    add('extractor-support', av / 'module/foundation', ['ColorUtils_ndk.cpp'], 'c++', [],
        [av / 'module/foundation/include/media/stagefright/foundation'])
    for directory, library in EXTRACTORS:
        root = av / 'module/extractors' / directory
        table = android_bp.modules((root / 'Android.bp').read_text())
        name = [n for n, v in table.items() if v.get('@type') == 'cc_library' or v.get('@type') == 'cc_library_shared'][0]
        m = android_bp.merged(table, name)
        tag = directory
        # FLACExtractor links libFLAC statically, as libFLAC is built here
        # (FLAC__NO_DLL; without it its calls go through dllimport thunks).
        add('extractor-' + tag, root, m['srcs'], 'c++', defines(m.get('cflags', [])) + ['-DGETEXTRACTORDEF=AndroDosGetExtractorDef_' + tag]
            + (['-DFLAC__NO_DLL'] if tag == 'flac' else []),
            [root / d for d in m.get('local_include_dirs', [])] + [root / 'include', src / 'external/flac/include', tremolo, webm])
    # libstagefright's extractor front end (what MediaExtractor's JNI and
    # libmediandk's AMediaExtractor use) and libdatasource.
    stagefright = av / 'libstagefright'
    # MediaExtractorFactory lists the media APEX's extractor directory (extractor-factory/dirent.h).
    add('stagefright', stagefright, ['MediaExtractorFactory.cpp'], 'c++', [], [HOST / 'extractor-factory'])
    add('stagefright', stagefright, ['NuMediaExtractor.cpp', 'MediaExtractor.cpp', 'MediaTrack.cpp',
                                     'MediaSource.cpp', 'RemoteMediaExtractor.cpp', 'RemoteMediaSource.cpp', 'InterfaceUtils.cpp',
                                     'CallbackDataSource.cpp', 'CallbackMediaSource.cpp', 'Utils.cpp', 'HevcUtils.cpp'], 'c++', [],
        [stagefright, stagefright / 'include'])
    add('datasource', av / 'libdatasource', ['DataSourceFactory.cpp', 'FileSource.cpp', 'HTTPBase.cpp',
                                             'MediaHTTP.cpp', 'NuCachedSource2.cpp'], 'c++', [])
    # DataURISource.cpp reaches ALOGE through headers Android's libraries include transitively.
    add('datasource', av / 'libdatasource', ['DataURISource.cpp'], 'c++', ['-include', 'utils/Log.h'])
    # libmediahelper's AudioParameter (libstagefright's Utils builds HAL parameters with it).
    add('mediahelper', av / 'libmediahelper', ['AudioParameter.cpp'], 'c++', [])
    # Milestone 3: MediaMuxer and its writers (MPEG-4, WebM, Ogg) from
    # libstagefright, and libogg (the Ogg writer's page framing).
    ogg = src / 'external/libogg'
    add('ogg', ogg, bp(src, 'external/libogg/Android.bp', 'libogg')['srcs'], 'c', [], [ogg / 'include'])
    # The host stand-ins of the JNI's headers first (jni/: MediaCodec, gui), as the JNI units see them.
    add('muxer', stagefright, ['MediaMuxer.cpp', 'MPEG4Writer.cpp', 'MediaAdapter.cpp', 'OggWriter.cpp'], 'c++', [],
        [HOST / 'jni', stagefright, stagefright / 'include', stagefright / 'webm/include', ogg / 'include', av / 'module/esds/include'])
    webm_writer = stagefright / 'webm'
    add('muxer', webm_writer, bp(src, AV + '/libstagefright/webm/Android.bp', 'libstagefright_webm')['srcs'], 'c++', [],
        [HOST / 'jni', webm_writer / 'include/webm', webm_writer / 'include', stagefright / 'include'])
    # Milestone 3: MediaPlayer in process. libmedia's MediaPlayer client
    # (mediaplayer.cpp) over the host media player service
    # (player/player_service.cpp: MediaPlayerService::Client's role), and the
    # original NuPlayer of libmediaplayerservice with the parts of
    # libstagefright it uses (MediaClock, the video frame scheduler,
    # AnotherPacketSource, timed text). NuPlayer's network sources (HTTP
    # live streaming, RTSP, RTP, MPEG-2 TS streams) and its DRM and wake-lock
    # helpers are host stand-ins that refuse (player/nuplayer_host.cpp).
    nuplayer = av / 'libmediaplayerservice/nuplayer'
    player_includes = [HOST / 'jni', HOST / 'player', nuplayer / 'include/nuplayer', nuplayer / 'include', av / 'libmediaplayerservice/include',
                       av / 'libmediaplayerservice/datasource/include',
                       av / 'module/mpeg2ts/include', stagefright / 'timedtext/include', stagefright, stagefright / 'include',
                       av / 'module/esds/include']
    add('player', nuplayer, ['GenericSource.cpp', 'NuPlayer.cpp', 'NuPlayerCCDecoder.cpp', 'NuPlayerDecoder.cpp',
                             'NuPlayerDecoderBase.cpp', 'NuPlayerDecoderPassThrough.cpp', 'NuPlayerDriver.cpp', 'NuPlayerDrm.cpp',
                             'NuPlayerRenderer.cpp'],
        'c++', [], player_includes)
    add('player', stagefright, ['MediaClock.cpp', 'VideoFrameSchedulerBase.cpp'], 'c++', [], player_includes)
    add('player', av / 'module/mpeg2ts', ['AnotherPacketSource.cpp'], 'c++', [], [av / 'module/mpeg2ts/include/mpeg2ts'] + player_includes)
    add('player', stagefright / 'timedtext', ['TextDescriptions.cpp'], 'c++', [], [stagefright / 'timedtext/include/timedtext'] + player_includes)
    add('player', av / 'libmedia', ['mediaplayer.cpp', 'BufferingSettings.cpp'], 'c++', [], player_includes)
    add('player', av / 'libmediaplayerservice/datasource', ['PlayerServiceDataSourceFactory.cpp', 'PlayerServiceFileSource.cpp',
                                                          'PlayerServiceMediaHTTP.cpp'], 'c++', [], player_includes)
    add('player-host', HOST / 'player', ['player_service.cpp', 'nuplayer_host.cpp', 'video_frame_scheduler.cpp'], 'c++', ['-D__ANDROID__'],
        player_includes)
    # NDK media format (libmediandk_format and libmedia_ndkformatpriv)
    add('ndk', av / 'ndk', ['NdkMediaFormat.cpp'], 'c++', ['-DEXPORT='])
    add('ndk', av / 'libmedia', ['NdkMediaErrorPriv.cpp', 'NdkMediaFormatPriv.cpp'], 'c++', ['-DEXPORT='])
    # Host code standing in for services, HALs and kernel interfaces (see the header).
    add('host', HOST, ['media_modules.cpp', 'dmabuf_heap.cpp', 'binder_media.cpp', 'media_host.cpp', 'c2_graphic.cpp', 'video_output.cpp'], 'c++', ['-D__ANDROID__'])
    # MediaRecorder's encoder and file (the JNI's MediaCodec.h stand-in first, as for the muxer).
    add('host', HOST / 'player', ['recorder_writer.cpp', 'aac_encoder.cpp'], 'c++', ['-D__ANDROID__'],
        [HOST / 'jni', stagefright, stagefright / 'include'] + [aac / d for d in m_aac['export_include_dirs']])
    if target == 'windows':
        add('host', HOST / 'win32', ['posix_compat.cpp', 'mman.cpp'], 'c++', [])
        add('host', HOST / 'jni', ['guest_fd.cpp'], 'c++', [])
        # Windows' H.264 encoder (Media Foundation), for the apps that record.
        add('host', HOST / 'encoder', ['mf_video_encoder.cpp'], 'c++', [])
        # NuMediaExtractor duplicates an app's descriptor: a libcore one here (jni/guest_fd.cpp).
        for u in out:
            if u['name'] == 'stagefright/NuMediaExtractor.cpp': u['flags'].append('-Ddup=AndroDosMediaGuestDup')
            # The path an app gives MediaExtractor is a guest's (jni/guest_fd.cpp).
            if u['name'] == 'datasource/FileSource.cpp': u['flags'].append('-Dopen=AndroDosMediaGuestOpen')
            # MediaMuxer's writers duplicate the app's descriptor too; WebmWriter first checks its access mode.
            if u['name'] in ('muxer/MPEG4Writer.cpp', 'muxer/OggWriter.cpp', 'muxer/WebmWriter.cpp'): u['flags'].append('-Ddup=AndroDosMediaGuestDup')
            if u['name'] == 'muxer/WebmWriter.cpp': u['flags'].append('-Dfcntl=AndroDosMediaGuestFcntl')
            # MediaWriter::isFdOpenModeValid (inline in MediaWriter.h) checks the app's
            # descriptor: its access mode and that it seeks. The two units that
            # use it, MediaMuxer::create and WebmWriter's own check, use fcntl and
            # lseek64 for nothing else (WebmWriter's writes seek in WebmElement.cpp).
            if u['name'] == 'muxer/MediaMuxer.cpp': u['flags'] += ['-Dfcntl=AndroDosMediaGuestFcntl', '-Dlseek64=AndroDosMediaGuestLseek64']
            if u['name'] == 'muxer/WebmWriter.cpp': u['flags'].append('-Dlseek64=AndroDosMediaGuestLseek64')
    return out


def platform_units(snapshot, target, complete):
    """The Android platform libraries under the media code (libbase, liblog,
    libutils, libcutils, fmtlib). In the Windows engine the core build and the
    resource provider already link libbase, liblog and part of libutils; the
    archive adds the rest. complete: all of them, for a standalone program
    (the reference tool)."""
    s = snapshot
    rows = []
    def add(group, root, names, lang='c++', flags=()):
        for name in names:
            rows.append({'name': group + '/' + name, 'path': root / name, 'lang': lang, 'flags': list(flags), 'includes': []})
    cutils = s / 'system/core/libcutils'
    utils = s / 'system/core/libutils'
    # A native handle's descriptors may be the host dma-buf heap's (dmabuf_heap.cpp).
    add('cutils', cutils, ['native_handle.cpp'],
        flags=['-Dclose=AndroDosMediaClose', '-Ddup=AndroDosMediaDup'] if target == 'windows' else [])
    add('cutils', cutils, ['properties.cpp'])
    add('utils', utils, ['SystemClock.cpp', 'Timers.cpp', 'NativeHandle.cpp'])
    if complete:
        add('cutils', cutils, ['trace-host.cpp'])
        add('utils', utils / 'binder', ['Errors.cpp', 'RefBase.cpp', 'SharedBuffer.cpp', 'String16.cpp', 'String8.cpp',
                                        'StrongPointer.cpp', 'Unicode.cpp', 'VectorImpl.cpp'])
        add('utils', utils, ['FileMap.cpp', 'JenkinsHash.cpp', 'LightRefBase.cpp', 'Threads.cpp', 'misc.cpp'])
        add('base', s / 'system/libbase', ['logging.cpp', 'stringprintf.cpp', 'strings.cpp', 'threads.cpp',
                                           'file.cpp', 'parsebool.cpp', 'posix_strerror_r.cpp', 'chrono_utils.cpp', 'hex.cpp'] +
            (['errors_windows.cpp', 'utf8.cpp'] if target == 'windows' else []))
        add('log', s / 'system/logging/liblog', ['logger_write.cpp', 'logger_name.cpp', 'log_event_list.cpp', 'log_event_write.cpp',
                                                 'logprint.cpp', 'properties.cpp'] + ([] if target == 'windows' else ['log_time.cpp']),
            flags=['-DLIBLOG_LOG_TAG=1006', '-DSNET_EVENT_LOG_TAG=1397638484'])
        add('fmt', s / 'external/fmtlib/src', ['format.cc'])
        # libbase's host property store, with the libstdc++ adaptation the
        # core build applies to it (art-dex-windows-build.py: its set
        # comparator's calls made const, which libc++ does not require).
        rows.append({'name': 'base/properties.cpp', 'path': None, 'lang': 'c++', 'flags': [], 'includes': [],
                     'derive': (s / 'system/libbase/properties.cpp', [('const prop_info& rhs) {', 'const prop_info& rhs) const {', 2),
                                                                      ('std::string_view rhs) {', 'std::string_view rhs) const {', 1)])})
    return rows


def parse_reference(text):
    """media-codec-reference's lines. Audio: PATH mime=... decoder=... rate=...
    channels=... bytes=... sha256=... (PATH#audio: the sound of a video file).
    Video (milestone 3): PATH mime=... decoder=... width=... height=...
    frames=... first_us=... last_us=... ordered=0|1 buffer_bytes=...
    buffer_sha256=... image_bytes=... image_sha256=... times_sha256=..."""
    rows = {}
    for line in text.splitlines():
        match = re.match(r'^(\S+) mime=(\S+) decoder=(\S+) rate=(\d+) channels=(\d+) bytes=(\d+) sha256=([0-9a-f]{64})$', line)
        if match:
            rows[Path(match.group(1)).name] = {'mime': match.group(2), 'decoder': match.group(3), 'rate': int(match.group(4)),
                                               'channels': int(match.group(5)), 'bytes': int(match.group(6)), 'sha256': match.group(7)}
        match = re.match(r'^(\S+) mime=(\S+) decoder=(\S+) width=(\d+) height=(\d+) frames=(\d+) first_us=(-?\d+) last_us=(-?\d+) '
                         r'ordered=([01]) buffer_bytes=(\d+) buffer_sha256=([0-9a-f]{64}) image_bytes=(\d+) image_sha256=([0-9a-f]{64}) '
                         r'times_sha256=([0-9a-f]{64})$', line)
        if match:
            g = match.groups()
            rows[Path(g[0]).name] = {'mime': g[1], 'decoder': g[2], 'width': int(g[3]), 'height': int(g[4]), 'frames': int(g[5]),
                                     'first_us': int(g[6]), 'last_us': int(g[7]), 'ordered': g[8] == '1', 'buffer_bytes': int(g[9]),
                                     'buffer_sha256': g[10], 'image_bytes': int(g[11]), 'image_sha256': g[12], 'times_sha256': g[13]}
    return rows


def ffmpeg_pictures(ffmpeg, path):
    """FFmpeg's own decode of a clip's first video track as yuv420p raw video:
    an implementation independent of Android's (H.264, VP8, VP9 and AV1
    decoding is exact by their specifications), (bytes, SHA-256)."""
    proc = subprocess.run([ffmpeg, '-v', 'error', '-threads', '1', '-i', str(path), '-map', '0:v:0', '-f', 'rawvideo', '-pix_fmt', 'yuv420p', '-'],
                          capture_output=True, timeout=300)
    require(proc.returncode == 0, 'FFmpeg could not decode %s: %s' % (path, proc.stderr[-2000:]))
    return len(proc.stdout), hashlib.sha256(proc.stdout).hexdigest()


def tone(samples, rate, channels, channel, hertz):
    """The level (0 to 1, full scale) of one frequency in 16-bit PCM."""
    pcm = struct.unpack('<%dh' % (len(samples) // 2), samples)[channel::channels]
    # The middle second: whole periods, away from the encoder's start and end.
    middle = pcm[len(pcm) // 2 - rate // 2:len(pcm) // 2 - rate // 2 + rate]
    sine = sum(v * math.sin(2 * math.pi * hertz * i / rate) for i, v in enumerate(middle))
    cosine = sum(v * math.cos(2 * math.pi * hertz * i / rate) for i, v in enumerate(middle))
    return math.hypot(sine, cosine) * 2 / len(middle) / 32768


def recorded_tone(tool, out):
    """What MediaRecorder writes with (player/recorder_writer.cpp), checked by
    decoding it: three seconds of the microphone's test tone (1000 Hz, a
    quarter of full scale in the first channel, an eighth in the second)."""
    folder = out / 'recorded'
    if folder.exists(): shutil.rmtree(folder)
    folder.mkdir()
    proc = subprocess.run([str(tool), '--record-tone', str(folder)], capture_output=True, text=True, timeout=300)
    (out / 'recorded.log').write_text(proc.stdout + proc.stderr)
    require(proc.returncode == 0, 'The recorder writer failed: ' + proc.stdout[-2000:])
    files = sorted(f for f in folder.iterdir())
    pcm = folder / 'pcm'; pcm.mkdir()
    proc = subprocess.run([str(tool), '--dump', str(pcm), *map(str, files)], capture_output=True, text=True, timeout=300)
    (out / 'recorded-decode.log').write_text(proc.stdout + proc.stderr)
    require(proc.returncode == 0, 'The recorded files do not decode: ' + proc.stdout[-2000:])
    rows = parse_reference(proc.stdout)
    require(sorted(rows) == [f.name for f in files] and len(files) == 6, 'The recorded files do not all decode')
    for file in files:
        row = rows[file.name]; data = (pcm / (file.name + '.pcm')).read_bytes()
        row['seconds'] = round(len(data) / 2 / row['channels'] / row['rate'], 3)
        row['levels'] = [round(tone(data, row['rate'], row['channels'], c, 1000), 4) for c in range(row['channels'])]
        # All of the sound, and at most four access units more (the encoder's delay and the last unit's rest).
        unit = (2048 if '-he-' in file.name else 1024) / row['rate']
        require(3 <= row['seconds'] <= 3 + 4 * unit, '%s: %s seconds' % (file.name, row['seconds']))
        mono = '-mono' in file.name  # SBR streams may decode as two equal channels
        for channel, level in enumerate(row['levels']):
            expected = 0.25 if channel == 0 or mono else 0.125
            require(abs(level - expected) < expected * 0.1, '%s: the tone at %s in channel %d' % (file.name, level, channel))
    return rows


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--sources', required=True); p.add_argument('--output', required=True)
    p.add_argument('--target', choices=['windows', 'linux'], required=True)
    p.add_argument('--core-build', help='Core build directory (windows: its compiler flags)')
    p.add_argument('--snapshot', help='The ART source snapshot (system/core, libbase, liblog of the core build)')
    p.add_argument('--java-native', help='Windows: the Java native build (its checked nativehelper headers: MAKE_JNI_* over the SysV bridge)')
    p.add_argument('--only', help='Regular expression of unit names to compile (development)')
    p.add_argument('--reference-media', nargs='+', help='Linux: decode the media files of these directories with the reference tool into reference.json')
    p.add_argument('--ffmpeg', help='Linux: also decode the video files with this FFmpeg; its pictures must equal the reference')
    p.add_argument('--reuse', action='store_true', help='Reuse unchanged objects of an earlier run (development only)')
    p.add_argument('--jobs', type=int, default=3); a = p.parse_args()
    sources = Path(a.sources).resolve(); src = sources / 'source'
    out = Path(a.output).resolve(); out.mkdir(parents=True, exist_ok=True); objects = out / 'objects'; objects.mkdir(exist_ok=True)
    report = {'target': a.target, 'compiled': False, 'linked': False, 'java_executed': False, 'sources': [], 'builder_sha256': sha(__file__)}
    def save(): (out / 'report.json').write_text(json.dumps(report, indent=2, default=str) + '\n')
    save()
    try:
        lock = ROOT / 'art/framework/media-codec-inputs.lock.json'
        if (sources / 'report.json').is_file():
            s = read(sources / 'report.json'); require(s['verified'] and s['lock_sha256'] == sha(lock), 'Changed original media codec sources')
            for row in read(sources / 'source-manifest.json'):
                file = sources / row['file']; require(file.is_file() and not file.is_symlink() and sha(file) == row['sha256'], 'Changed original media input')
            report['source_report_sha256'] = sha(sources / 'report.json')
        if a.target == 'windows':
            core = Path(a.core_build).resolve(); b = read(core / 'report.json'); require(b['passed'], 'Core build required')
            base = b['compiler_flags']; toolchain = base[:3]
            require(toolchain[1] == '--target=x86_64-w64-windows-gnu', 'Unexpected core toolchain')
            cxx = [f for f in base if not f.startswith('-std=')]
            snapshot = Path(a.snapshot).resolve() / 'source'
            cxx += ['-I', str(snapshot / 'system/core/libutils/binder/include')]
            if a.java_native:
                # The checked nativehelper view (the Java native build's patched
                # copy), ahead of the core's, as the resource provider's JNI uses.
                native = Path(a.java_native).resolve() / 'source/libnativehelper'
                cxx = cxx[:3] + sum((['-I', str(native / d)] for d in ['include_jni', 'include', 'include_platform_header_only']), []) + cxx[3:]
            report['core_build_report_sha256'] = sha(core / 'report.json')
        else:
            cxx = ['clang++-18', '-O2', '-DNDEBUG', '-D_FILE_OFFSET_BITS=64', '-fPIC', '-ffunction-sections', '-fdata-sections',
                   '-ftrivial-auto-var-init=zero', '-Werror=return-type']
            for d in ['system/libbase/include', 'system/logging/liblog/include', 'system/core/libcutils/include', 'system/core/libutils/include',
                      'system/core/libutils/binder/include', 'system/core/libsystem/include', 'external/fmtlib/include']:
                cxx += ['-I', str(Path(a.snapshot).resolve() / 'source' / d)]
        # Host stand-ins: the codec ones, the media/Binder ones shared with the
        # audio JNI of the resource provider (one definition per type in the
        # image), and the in-process Parcel bridge.
        host = [HOST, HOST / ('win32' if a.target == 'windows' else 'glibc'), ROOT / 'art/framework/windows/media',
                ROOT / 'art/framework/windows/sqlite']
        host_state = hashlib.sha256(b''.join(sha(f).encode() for d in host for f in sorted(d.rglob('*')) if f.is_file())).hexdigest()
        includes = [d for d in host if d.is_dir()] + common_includes(src) + [out / 'generated-aconfig']
        generated = out / 'generated-aconfig'; generated.mkdir(exist_ok=True)
        report['aconfig'] = []
        for declarations, header in ACONFIG:
            text = aconfig_header((src / declarations).read_text())
            (generated / header).write_text(text)
            report['aconfig'].append({'declarations': declarations, 'sha256': sha(src / declarations), 'header': header,
                                      'header_sha256': sha(generated / header)})
        selected = units(src, a.target)
        # libogg (the Ogg writer's) and Tremolo's own copy of Ogg framing (the
        # Vorbis decoder's) are separate libraries on Android and define the
        # same names; in this one image libogg's public functions are renamed
        # for the units that build or call them (ogg.h's own declarations).
        ogg_functions = re.findall(r'^extern\s+[^(;]*?\b(\w+)\s*\(', (src / 'external/libogg/include/ogg/ogg.h').read_text(), re.M)
        require(len(ogg_functions) > 50, 'Unexpected libogg header')
        (generated / 'libogg_rename.h').write_text('#pragma once\n// Generated by scripts/media-codec-build.py from libogg\'s ogg.h.\n' +
                                                    ''.join('#define %s AndroDosLibogg_%s\n' % (f, f) for f in ogg_functions))
        report['libogg_renamed'] = len(ogg_functions)
        # frameworks/av/include/media/MediaPlayerInterface.h is a symbolic
        # link to libmediaplayerservice's header in AOSP; source archives keep
        # links unmaterialized, so the build materializes this one (milestone 3).
        (generated / 'media').mkdir(exist_ok=True)
        shutil.copyfile(src / AV / 'libmediaplayerservice/include/MediaPlayerInterface.h', generated / 'media/MediaPlayerInterface.h')
        for u in selected:
            if u['name'].startswith('ogg/') or u['name'] == 'muxer/OggWriter.cpp':
                u['flags'] += ['-include', str(generated / 'libogg_rename.h')]
        snapshot_root = Path(a.snapshot).resolve() / 'source'
        selected += platform_units(snapshot_root, a.target, False)
        # The reference tool: a standalone program, for Linux (the
        # bit-exactness reference) and for Windows (the same decode outside
        # the app, on the Windows host).
        tool_units = platform_units(snapshot_root, a.target, True)[len(platform_units(snapshot_root, a.target, False)):]
        tool_units.append({'name': 'host/reference.cpp', 'path': HOST / 'reference.cpp', 'lang': 'c++', 'flags': ['-D__ANDROID__'], 'includes': []})
        if a.target == 'windows':
            # The original media JNI (MediaCodec, MediaExtractor, MediaCodecList
            # and their helpers) with windows-media-jni.patch (its tables through
            # MAKE_JNI_NATIVE_METHOD and the three function types the checker
            # rejects), and its host: the host MediaCodec, MediaCodecList and
            # the JNI registration (art/framework/windows/mediacodec/jni).
            jni = out / 'media-jni'
            if jni.exists(): shutil.rmtree(jni)
            shutil.copytree(src / 'frameworks/base/media/jni', jni)
            patch = ROOT / 'art/framework/windows-media-jni.patch'
            members = re.findall(r'^--- a/(.+)$', patch.read_text(), re.M)
            require(members == ['android_media_MediaCodec.cpp', 'android_media_MediaExtractor.cpp', 'android_media_MediaCodecList.cpp',
                                'soundpool/android_media_SoundPool.cpp'], 'Unexpected media JNI patch members')
            changes = [{'file': name, 'original_sha256': sha(jni / name)} for name in members]
            for mode in [['--dry-run'], []]:
                proc = subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *mode, '-i', str(patch)], cwd=jni, capture_output=True, text=True)
                (out / ('jni-patch-check.log' if mode else 'jni-patch.log')).write_text(proc.stdout + proc.stderr)
                require(proc.returncode == 0, 'Media JNI patch failed: ' + proc.stdout + proc.stderr)
            for row in changes: row['compiled_sha256'] = sha(jni / row['file'])
            report['jni_patch'] = {'patch_sha256': sha(patch), 'files': changes}
            # Milestone 3: MediaMuxer's JNI, its table through MAKE_JNI_NATIVE_METHOD
            # (windows-media-muxer-jni.patch, made by jni-table-convert.py; nothing else changes).
            # ... and MediaPlayer's, MediaRecorder's and MediaMetadataRetriever's
            # (windows-media-player-jni.patch, windows-media-recorder-jni.patch,
            # windows-media-retriever-jni.patch, the same tool).
            milestone3_members = []
            for key, file_name, expected in [('jni_muxer_patch', 'windows-media-muxer-jni.patch', ['android_media_MediaMuxer.cpp']),
                                              ('jni_player_patch', 'windows-media-player-jni.patch', ['android_media_MediaPlayer.cpp']),
                                              ('jni_recorder_patch', 'windows-media-recorder-jni.patch', ['android_media_MediaRecorder.cpp']),
                                              ('jni_retriever_patch', 'windows-media-retriever-jni.patch', ['android_media_MediaMetadataRetriever.cpp'])]:
                extra_patch = ROOT / 'art/framework' / file_name
                extra_members = re.findall(r'^--- a/(.+)$', extra_patch.read_text(), re.M)
                require(extra_members == expected, 'Unexpected JNI patch members: ' + file_name)
                extra_changes = [{'file': name, 'original_sha256': sha(jni / name)} for name in extra_members]
                for mode in [['--dry-run'], []]:
                    proc = subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *mode, '-i', str(extra_patch)], cwd=jni, capture_output=True, text=True)
                    (out / (key + ('-check.log' if mode else '.log'))).write_text(proc.stdout + proc.stderr)
                    require(proc.returncode == 0, file_name + ' failed: ' + proc.stdout + proc.stderr)
                for row in extra_changes: row['compiled_sha256'] = sha(jni / row['file'])
                report[key] = {'patch_sha256': sha(extra_patch), 'files': extra_changes}
                milestone3_members += extra_members
            report['jni_natives'] = sum(len(re.findall(r'MAKE_JNI_NATIVE_METHOD\(', (jni / name).read_text())) for name in members + milestone3_members)
            jni_dirs = [HOST / 'jni', jni, ROOT / 'art/framework/windows', ROOT / 'art/windows/java', src / 'external/piex', src / 'frameworks/base/core/jni/include']
            for name in ['android_media_MediaCodec.cpp', 'android_media_MediaExtractor.cpp', 'android_media_MediaCodecList.cpp',
                         'android_media_Streams.cpp', 'android_media_MediaDataSource.cpp', 'android_media_MediaMuxer.cpp',
                         'android_media_MediaPlayer.cpp', 'android_media_MediaRecorder.cpp', 'android_media_SyncParams.cpp']:
                flags = ['-D__ANDROID__', '-DANDRODOS_ART_CRITICAL_JNI']
                # Its access check of the app's descriptor (jni/guest_fd.cpp).
                if name == 'android_media_MediaMuxer.cpp': flags.append('-Dfcntl=AndroDosMediaGuestFcntl')
                # libmedia_jni's JNI_OnLoad (it registers every media class),
                # called by the host's (jni/media_jni.cpp).
                if name == 'android_media_MediaPlayer.cpp': flags.append('-DJNI_OnLoad=AndroDosMediaPlayerJniOnLoad')
                selected.append({'name': 'media-jni/' + name, 'path': jni / name, 'lang': 'c++', 'flags': flags,
                                 'includes': jni_dirs + [src / AV / 'libmediaplayerservice/include', src / 'frameworks/base/core/jni']})
            # libmedia's MediaRecorder client, over the host recorder
            # (jni/media_recorder.cpp). It looks at the app's descriptor (jni/guest_fd.cpp).
            selected.append({'name': 'media-jni-lib/mediarecorder.cpp', 'path': src / AV / 'libmedia/mediarecorder.cpp', 'lang': 'c++',
                             'flags': ['-D__ANDROID__', '-Dfcntl=AndroDosMediaGuestFcntl'], 'includes': jni_dirs})
            # MediaMetadataRetriever: its JNI and libmedia's client over the
            # original StagefrightMetadataRetriever, its frame decoder and
            # colour converter, and the character set detector of old tags;
            # retriever/ is the service's side. windows-media-retriever.patch
            # leaves out the GPU's drawing of HDR pictures and takes the
            # service of this process.
            retriever = out / 'media-retriever'
            if retriever.exists(): shutil.rmtree(retriever)
            retriever.mkdir()
            patch = ROOT / 'art/framework/windows-media-retriever.patch'
            members = re.findall(r'^--- a/(.+)$', patch.read_text(), re.M)
            require(members == ['FrameDecoder.cpp', 'mediametadataretriever.cpp'], 'Unexpected retriever patch members')
            shutil.copyfile(src / AV / 'libstagefright/FrameDecoder.cpp', retriever / 'FrameDecoder.cpp')
            shutil.copyfile(src / AV / 'libmedia/mediametadataretriever.cpp', retriever / 'mediametadataretriever.cpp')
            changes = [{'file': name, 'original_sha256': sha(retriever / name)} for name in members]
            for mode in [['--dry-run'], []]:
                proc = subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *mode, '-i', str(patch)], cwd=retriever, capture_output=True, text=True)
                (out / ('retriever-patch-check.log' if mode else 'retriever-patch.log')).write_text(proc.stdout + proc.stderr)
                require(proc.returncode == 0, 'Retriever patch failed: ' + proc.stdout + proc.stderr)
            for row in changes: row['compiled_sha256'] = sha(retriever / row['file'])
            report['retriever_patch'] = {'patch_sha256': sha(patch), 'files': changes}
            icu = core / 'extra/source/external/icu'
            retriever_dirs = [HOST / 'retriever'] + jni_dirs + [src / AV / 'libmediaplayerservice', src / AV / 'libmediaplayerservice/include',
                              src / AV / 'libmediaplayerservice/datasource/include', src / AV / 'libstagefright', src / AV / 'libstagefright/include',
                              icu / 'android_icu4c/include', icu / 'icu4c/source/common', icu / 'icu4c/source/i18n']
            for path in [retriever / 'FrameDecoder.cpp', retriever / 'mediametadataretriever.cpp', jni / 'android_media_MediaMetadataRetriever.cpp',
                         HOST / 'retriever/metadata_retriever.cpp', src / AV / 'libmediaplayerservice/StagefrightMetadataRetriever.cpp',
                         src / AV / 'libstagefright/colorconversion/ColorConverter.cpp',
                         src / AV / 'libmedia/CharacterEncodingDetector.cpp', src / AV / 'libmedia/StringArray.cpp']:
                selected.append({'name': 'media-jni-retriever/' + path.name, 'path': path, 'lang': 'c++',
                                 # ANDROID_LINK_SHARED_ICU4C: ICU is the engine's own (AndroDosIcu.dll).
                                 'flags': ['-D__ANDROID__', '-DANDRODOS_ART_CRITICAL_JNI', '-DANDROID_LINK_SHARED_ICU4C',
                                           '-include', str(HOST / 'retriever/retriever_prelude.h')], 'includes': retriever_dirs})
            # libmedia's codec information (MediaCodecInfo and the native
            # capabilities) and libstagefright's list writer, as the platform
            # libraries they are (not APEX).
            for name in ['MediaCodecInfo.cpp', 'CodecCapabilities.cpp', 'AudioCapabilities.cpp', 'VideoCapabilities.cpp',
                         'EncoderCapabilities.cpp', 'CodecCapabilitiesUtils.cpp', 'MediaCodecBuffer.cpp']:
                selected.append({'name': 'media-jni-lib/' + name, 'path': src / AV / 'libmedia' / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__'], 'includes': jni_dirs})
            for name in ['MediaCodecListWriter.cpp', 'CodecErrorLog.cpp']:
                selected.append({'name': 'media-jni-lib/' + name, 'path': src / AV / 'libstagefright' / name,
                                 'lang': 'c++', 'flags': ['-D__ANDROID__'], 'includes': jni_dirs})
            # piex (external/piex): the raw-image preview reader of the JNI's
            # stream helpers (android_media_Streams.cpp, for ExifInterface).
            piex = src / 'external/piex'
            for name in ['src/piex.cc', 'src/piex_cr3.cc', 'src/tiff_parser.cc', 'src/binary_parse/cached_paged_byte_array.cc',
                         'src/binary_parse/range_checked_byte_ptr.cc', 'src/image_type_recognition/image_type_recognition_lite.cc',
                         'src/tiff_directory/tiff_directory.cc']:
                selected.append({'name': 'media-jni-lib/piex/' + name.split('/')[-1], 'path': piex / name, 'lang': 'c++',
                                 'flags': [], 'includes': [piex]})
            # libmediandk's AMediaExtractor/AMediaCodec (what SoundPool decodes with).
            # The NDK headers mark availability with __INTRODUCED_IN (bionic's
            # sys/cdefs.h; nothing to mark here). NdkMediaCodec.h requires off_t
            # to be a long, the NDK ABI; on LLP64 that is the C runtime's 32-bit
            # off_t, so these units keep it (no _FILE_OFFSET_BITS=64). Their
            # file offsets are off64_t; off_t is only a codec buffer offset.
            ndk_flags = ['-D__INTRODUCED_IN(level)=', '-U_FILE_OFFSET_BITS']
            # (NdkJavaVMHelper.cpp's one function is the host's: jni/ndk_host.cpp.)
            for name in ['NdkMediaExtractor.cpp', 'NdkMediaCodec.cpp', 'NdkMediaDataSource.cpp', 'NdkMediaDataSourceCallbacks.cpp']:
                flags = ['-D__ANDROID__', '-DEXPORT='] + ndk_flags
                # Its descriptor entry is wrapped by jni/ndk_host.cpp: a native
                # (C runtime) descriptor, not one of the app's (jni/guest_fd.cpp).
                if name == 'NdkMediaExtractor.cpp': flags.append('-DAMediaExtractor_setDataSourceFd=AndroDosNdkExtractorSetDataSourceFd')
                selected.append({'name': 'media-jni-lib/' + name, 'path': src / AV / 'ndk' / name, 'lang': 'c++',
                                 'flags': flags, 'includes': jni_dirs + [src / AV / 'ndk']})
            # SoundPool (frameworks/base media/jni/soundpool) over AMediaExtractor/
            # AMediaCodec and the host AudioTrack. Its JNI_OnLoad is reached
            # through libsoundpool.so (stub/soundpool_stub.cpp); Sound.cpp's
            # descriptor duplicate (fcntl F_DUPFD_CLOEXEC) goes to jni/guest_fd.cpp.
            soundpool = jni / 'soundpool'
            for name in ['SoundPool.cpp', 'Sound.cpp', 'SoundDecoder.cpp', 'SoundManager.cpp', 'Stream.cpp', 'StreamManager.cpp',
                         'android_media_SoundPool.cpp']:
                flags = ['-D__ANDROID__', '-DANDRODOS_ART_CRITICAL_JNI'] + ndk_flags
                if name == 'android_media_SoundPool.cpp': flags.append('-DJNI_OnLoad=AndroDosSoundPoolJniOnLoad')
                if name == 'Sound.cpp': flags += ['-include', str(HOST / 'jni/soundpool_fd.h')]
                selected.append({'name': 'media-jni/soundpool/' + name, 'path': soundpool / name, 'lang': 'c++', 'flags': flags,
                                 'includes': [soundpool] + jni_dirs})
            selected.append({'name': 'media-jni-lib/roundup.c', 'path': src / 'system/media/audio_utils/roundup.c', 'lang': 'c',
                             'flags': [], 'includes': []})
            for name in ['media_codec.cpp', 'media_codec_list.cpp', 'media_jni.cpp', 'parcel_forms.cpp', 'audio_output.cpp', 'media_recorder.cpp',
                         'video_input.cpp', 'encoder_thread.cpp', 'host_encoder.cpp']:
                directory = 'encoder' if name in ('video_input.cpp', 'encoder_thread.cpp', 'host_encoder.cpp') else 'jni'
                selected.append({'name': 'media-jni-host/' + name, 'path': HOST / directory / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__', '-DANDRODOS_ART_CRITICAL_JNI'], 'includes': [HOST / 'player'] + jni_dirs})
            for name in ['ndk_host.cpp', 'ndk_media.cpp']:
                selected.append({'name': 'media-jni-host/' + name, 'path': HOST / 'jni' / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__'] + ndk_flags, 'includes': jni_dirs + [src / AV / 'ndk']})
        else:
            # Linux (milestone 3): the reference tool also plays clips through
            # the original MediaPlayer client and NuPlayer (--play), so it
            # links the host MediaCodec and MediaCodecList with the libmedia
            # codec information they use (the JNI itself stays Windows-only).
            jni_dirs = [HOST / 'jni', src / 'frameworks/base/media/jni', ROOT / 'art/framework/windows',
                        snapshot_root / 'libnativehelper/include_jni', src / 'frameworks/base/core/jni/include']
            for name in ['MediaCodecInfo.cpp', 'CodecCapabilities.cpp', 'AudioCapabilities.cpp', 'VideoCapabilities.cpp',
                         'EncoderCapabilities.cpp', 'CodecCapabilitiesUtils.cpp', 'MediaCodecBuffer.cpp']:
                selected.append({'name': 'codec-host/' + name, 'path': src / AV / 'libmedia' / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__'], 'includes': jni_dirs})
            for name in ['MediaCodecListWriter.cpp', 'CodecErrorLog.cpp']:
                selected.append({'name': 'codec-host/' + name, 'path': src / AV / 'libstagefright' / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__'], 'includes': jni_dirs})
            for name in ['media_codec.cpp', 'media_codec_list.cpp', 'parcel_forms.cpp']:
                selected.append({'name': 'codec-host/' + name, 'path': HOST / 'jni' / name, 'lang': 'c++',
                                 'flags': ['-D__ANDROID__'], 'includes': jni_dirs})
            # The player service's event thread attaches to the app's VM (none in the tool): <jni.h>.
            for u in selected:
                if u['name'].startswith('player-host/'): u['includes'] = list(u['includes']) + [snapshot_root / 'libnativehelper/include_jni']
            tool_units[-1]['flags'].append('-DANDRODOS_REFERENCE_PLAYER')
            tool_units[-1]['includes'] = jni_dirs + [src / AV / 'libmediaplayerservice/include', src / AV / 'libmediaplayerservice/nuplayer/include']
        archived = len(selected)
        selected += tool_units
        prelude = HOST / ('win32' if a.target == 'windows' else 'glibc') / 'androdos_media_prelude.h'
        if a.only: selected = [u for u in selected if re.search(a.only, u['name'])]
        def command(u):
            flags = cxx[:1] + cxx[1:3] if a.target == 'windows' else cxx[:1]
            rest = cxx[3:] if a.target == 'windows' else cxx[1:]
            if u['lang'] == 'c':
                rest = [f for f in rest if f != '-fsized-deallocation']
                flags = [flags[0].replace('clang++', 'clang')] + flags[1:] + ['-x', 'c', '-std=gnu11']
            else:
                # Platform libraries as Soong builds them (C++20); the media
                # units with the core's C++23 (libstdc++ gives <stdatomic.h>,
                # which cutils/trace.h includes, to C++ only from C++23 on).
                flags = flags + (['-std=gnu++20'] if u['name'].split('/')[0] in ('base', 'log', 'utils', 'cutils', 'fmt') else ['-std=gnu++2b'])
            inc = []
            for d in [Path(x) for x in u['includes']] + host + includes:
                inc += ['-I', str(d)]
            # The unit's own directories first (its local headers; the JNI's
            # host stand-ins), then the host stand-ins, the media headers, and
            # the core's include closure.
            # The media modules are APEX modules on Android (com.android.media,
            # com.android.media.swcodec): Soong defines __ANDROID_APEX__ for them.
            # Except C2Store.cpp: libcodec2_vndk is also built for the platform
            # ("//apex_available:platform"), and that variant is the one used
            # here. Its APEX variant reads system properties from a static
            # initializer (_C2BlockPoolCache), which in one Windows image can run
            # before libbase's property store is constructed (it crashed the
            # resource provider's DLL initialization, run 48100628784); the
            # properties it reads (debug.codec2.*, ro.com.android.media.swcodec.ion.*)
            # are never set on this host, so both variants behave the same.
            apex = ['-D__ANDROID_APEX__'] if (u['name'].split('/')[0] in APEX_GROUPS or u['name'].startswith(('c2-', 'extractor'))) \
                and u['name'] != 'codec2/C2Store.cpp' else []
            android = ['-D__ANDROID__'] if u['name'].startswith(ANDROID_GROUPS) else []
            platform = u['name'].split('/')[0] in PLATFORM_GROUPS
            forced = [] if platform or u['name'].split('/')[0] in PORTABLE_GROUPS else ['-include', str(prelude)]
            return flags + inc + rest + forced + ['-Wno-unused-parameter', '-Wno-#warnings'] + apex + android + u['flags']
        derived = out / 'derived'; derived.mkdir(exist_ok=True)
        for u in selected:
            if u.get('derive'):
                original, edits = u['derive']; text = original.read_text()
                for old, new, count in edits:
                    require(text.count(old) == count, 'Adaptation drift: ' + u['name'])
                    text = text.replace(old, new)
                u['path'] = derived / Path(u['name']).name; u['path'].write_text(text)
                u['includes'] = [original.parent]
                report.setdefault('adaptations', []).append({'file': u['name'], 'original_sha256': sha(original), 'compiled_sha256': sha(u['path'])})
        def compile(u):
            target = objects / (u['name'].replace('/', '_') + '.o')
            cmd = command(u) + ['-ferror-limit=40', '-c', str(u['path']), '-o', str(target)]
            # --reuse (development): keep an object whose command and source are unchanged.
            stamp = target.with_suffix('.stamp'); key = hashlib.sha256((json.dumps(cmd) + sha(u['path']) + host_state).encode()).hexdigest()
            if a.reuse and target.exists() and stamp.exists() and stamp.read_text() == key:
                return {'file': u['name'], 'source_sha256': sha(u['path']), 'exit': 0, 'errors': [], 'object_sha256': sha(target), 'reused': True}
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=900)
            target.with_suffix('.log').write_text(proc.stdout + proc.stderr)
            if not proc.returncode: stamp.write_text(key)
            row = {'file': u['name'], 'source_sha256': sha(u['path']), 'exit': proc.returncode,
                   'errors': re.findall(r'(?:fatal )?error: (.*)', proc.stderr)[:8]}
            if not proc.returncode: row['object_sha256'] = sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile, selected):
                report['sources'].append(row); save()
                if row['exit']: print(json.dumps({k: row[k] for k in ['file', 'errors']}), flush=True)
        failed = [r['file'] for r in report['sources'] if r['exit']]
        report['failed'] = failed
        require(not failed, '%d of %d units failed' % (len(failed), len(selected)))
        report['compiled'] = True
        objs = [str(objects / (u['name'].replace('/', '_') + '.o')) for u in selected]
        if a.only: return
        platform = [o for o, u in zip(objs, selected) if u['name'].split('/')[0] in PLATFORM_GROUPS]
        # The reference tool has no Java: the media units without the JNI.
        # On Windows it does not play (no player units: their MediaCodec is the JNI's host one).
        media = [o for o, u in zip(objs, selected) if o not in platform and not o.endswith('host_reference.cpp.o')
                 and not u['name'].startswith('media-jni') and not (a.target == 'windows' and u['name'].startswith('player'))]
        reference = str(objects / 'host_reference.cpp.o')
        if a.target == 'windows':
            library = out / 'libAndroDosMediaCodec.a'
            if library.exists(): library.unlink()
            subprocess.run(['x86_64-w64-mingw32-ar', 'rcs', str(library), *objs[:archived]], check=True)
            report['static_archive'] = {'file': library.name, 'bytes': library.stat().st_size, 'sha256': sha(library), 'members': archived}
            tool = out / 'media-codec-reference.exe'
            lld = shutil.which('ld.lld-18') or shutil.which('ld.lld')
            gcc = Path(subprocess.check_output(['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a'], text=True).strip()).parent
            # MinGW runs constructors from the end of the list: the platform
            # libraries last, so they are initialized before the media modules
            # (C2Store.cpp reads system properties from a static initializer).
            cmd = cxx[:3] + ['-fuse-ld=' + lld, '-L' + str(gcc), '-static', '-pthread', reference, *media, *platform,
                             '-latomic', '-ladvapi32', '-lws2_32', '-lole32', '-o', str(tool)]
        else:
            tool = out / 'media-codec-reference'
            # Platform libraries first: ELF runs .init_array in link order.
            cmd = ['clang++-18', '-fuse-ld=lld', '-Wl,--error-limit=0', '-o', str(tool), *platform, reference, *media, '-lpthread', '-ldl']
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        (out / 'link.log').write_text(proc.stdout + proc.stderr)
        require(proc.returncode == 0, 'Reference link failed: ' + proc.stderr[-6000:])
        report['linked'] = True
        report['reference'] = {'file': tool.name, 'bytes': tool.stat().st_size, 'sha256': sha(tool)}
        if a.target == 'linux': report['recorded'] = recorded_tone(tool, out)
        if a.reference_media:
            # The bit-exactness reference: the PCM the original decoders give
            # on Linux for each test sound (MEDIA-HOST.md).
            require(a.target == 'linux', 'The reference runs on Linux')
            media = sorted((f for d in a.reference_media for f in Path(d).resolve().iterdir()), key=lambda f: f.name)
            # Output straight to files, so what was decoded survives a timeout.
            with open(out / 'reference.out', 'w') as stdout, open(out / 'reference.log', 'w') as stderr:
                proc = subprocess.run([str(tool), *map(str, media)], stdout=stdout, stderr=stderr, text=True, timeout=900)
            decoded = (out / 'reference.out').read_text()
            require(proc.returncode == 0, 'Reference decode failed: ' + decoded[-3000:])
            reference = parse_reference(decoded)
            # Every file decodes; a video file also gives its pictures, and its sound as NAME#audio.
            names = {r.split('#')[0] for r in reference}
            require(sorted(names) == [m.name for m in media], 'The reference did not decode every file')
            videos = sorted(r for r in reference if 'image_sha256' in reference[r])
            report['video_files'] = videos
            if a.ffmpeg:
                # Milestone 3: the pictures Android's decoders give must also be
                # FFmpeg's, an independent decoder, frame for frame.
                for name in videos:
                    size, digest = ffmpeg_pictures(a.ffmpeg, next(m for m in media if m.name == name))
                    row = reference[name]
                    require(size == row['image_bytes'] and digest == row['image_sha256'],
                            '%s: Android decodes %d bytes %s, FFmpeg %d bytes %s' % (name, row['image_bytes'], row['image_sha256'], size, digest))
                    row['ffmpeg_image_sha256'] = digest
                version = subprocess.run([a.ffmpeg, '-version'], capture_output=True, text=True).stdout.splitlines()[0]
                report['ffmpeg'] = {'version': version, 'files': videos, 'equal': True}
            # MediaMuxer (milestone 3): the AVC clip to MP4 and the VP9 clip to
            # WebM through the original writers; what the app's remux must give.
            remuxed, remuxed_decode = {}, {}
            clips = {m.name: m for m in media}
            if 'clip-avc.mp4' in clips and 'clip-vp9.webm' in clips:
                (out / 'remux').mkdir(exist_ok=True)
                proc = subprocess.run([str(tool), '--remux', str(out / 'remux/avc.mp4'), str(clips['clip-avc.mp4']),
                                       '--remux', str(out / 'remux/vp9.webm'), str(clips['clip-vp9.webm'])],
                                      capture_output=True, text=True, timeout=300)
                (out / 'remux.log').write_text(proc.stdout + proc.stderr)
                for line in proc.stdout.splitlines():
                    if line.startswith('remux='):
                        fields = dict(f.split('=', 1) for f in line.split())
                        remuxed[fields.pop('remux')] = fields
                require(proc.returncode == 0 and sorted(remuxed) == ['avc.mp4', 'vp9.webm'] and
                        all(r['same_data'] == '1' for r in remuxed.values()), 'MediaMuxer reference failed: ' + proc.stdout[-2000:])
                # The remuxed AVC file decoded again: its client buffers and
                # pictures must be the original clip's, bit for bit. Its
                # presentation times are what MPEG4Writer stored (it rounds
                # them to its 90 kHz-derived timescale: up to 100 us apart from
                # the original's), so they are the reference for the app's
                # decode of its own remux (remux_decode).
                proc = subprocess.run([str(tool), str(out / 'remux/avc.mp4')], capture_output=True, text=True, timeout=300)
                (out / 'remux-decode.log').write_text(proc.stdout + proc.stderr)
                again = parse_reference(proc.stdout).get('avc.mp4')
                original = reference['clip-avc.mp4']
                require(proc.returncode == 0 and again is not None and
                        all(again[k] == original[k] for k in ('decoder', 'mime', 'width', 'height', 'frames', 'first_us', 'last_us',
                                                               'buffer_bytes', 'buffer_sha256', 'image_bytes', 'image_sha256')),
                        'The remuxed AVC clip does not decode to the original pictures: %r vs %r' % (again, original))
                remuxed_decode = {'avc.mp4': again}
            # MediaPlayer (milestone 3): the AVC + AAC clip played through
            # libmedia's MediaPlayer and NuPlayer in the tool, the sound into a
            # real-time sink, the video to a counting queue (the codec's
            # Surface path without a compositor): prepared with the clip's
            # duration and size, every picture rendered (30), completion, a
            # seek to 500 ms and the 15 pictures from there to the end again;
            # the PCM NuPlayer wrote must be the decoders' own. Required, as
            # the Windows MediaPlayer gate is (MEDIA-HOST.md, milestone 3); the
            # verdict is also recorded (player.passed, player.failures).
            player = {}
            if 'clip-avc.mp4' in clips:
                try:
                    proc = subprocess.run([str(tool), '--play', str(clips['clip-avc.mp4'])], capture_output=True, text=True, timeout=120)
                    (out / 'player.log').write_text(proc.stdout + proc.stderr)
                    line = next((l for l in proc.stdout.splitlines() if l.startswith('play=')), '')
                    player = dict(f.split('=', 1) for f in line.split()) if line else {}
                    player['exit'] = str(proc.returncode)
                except subprocess.TimeoutExpired:
                    player = {'exit': 'timeout'}
                player['file'] = 'clip-avc.mp4'
                audio = reference.get('clip-avc.mp4#audio', {})
                expected = {'exit': '0', 'err': '0', 'completed': '1', 'seek': '1', 'replayed': '1', 'video': '320x240',
                            'duration_ms': '1000', 'position_after_seek_ms': '500', 'pictures': '30', 'pictures_after_seek': '15',
                            'audio_sha256': audio.get('sha256'), 'audio_frames': str(int(audio.get('bytes') or 0) // 4)}
                failures = ['%s=%r, expected %r' % (k, player.get(k), v) for k, v in expected.items() if player.get(k) != v]
                player['passed'] = not failures
                player['failures'] = failures
                player.pop('play', None)
                report['player'] = player
            (out / 'reference.json').write_text(json.dumps({'files': reference, 'remux': remuxed, 'remux_decode': remuxed_decode, 'player': player}, indent=2, sort_keys=True) + '\n')
            report['reference_sha256'] = sha(out / 'reference.json')
            require(not player or player.get('passed'), 'MediaPlayer reference failed: %r (decoded sound %r)' %
                    (player.get('failures'), reference.get('clip-avc.mp4#audio')))
    except BaseException as e:
        report['error'] = str(e); raise
    finally:
        save()
    print(json.dumps({k: report.get(k) for k in ['target', 'compiled', 'linked']}))


if __name__ == '__main__':
    main()
