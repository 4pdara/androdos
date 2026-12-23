// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The media.player service in the app's process (art/framework/MEDIA-HOST.md,
// milestone 3). On Android, android.media.MediaPlayer's JNI drives libmedia's
// MediaPlayer client (mediaplayer.cpp), which asks the media.player service
// (MediaPlayerService in mediaserver) to create an IMediaPlayer; the
// service's Client makes the player (NuPlayerDriver, through
// MediaPlayerFactory), gives it an AudioSink (MediaPlayerService::AudioOutput
// over AudioTrack), and forwards the player's events to the client.
//
// Here there is no mediaserver: the original MediaPlayer client runs over
// this in-process service, whose Client plays MediaPlayerService::Client's
// role for one player, NuPlayer (the only player MediaPlayerFactory makes for
// files, descriptors, data sources and URLs since Android 9). The AudioSink
// is the host's (audio_output.cpp: over the host AudioTrack, so the sound
// goes to the host audio server of milestone 1). Design note in
// MEDIA-HOST.md ("MediaPlayer: in process").
#include <media/IMediaDeathNotifier.h>
#include <media/IMediaPlayer.h>
#include <media/IMediaPlayerClient.h>
#include <media/IMediaPlayerService.h>
#include <media/IMediaCodecList.h>
#include <media/IMediaMetadataRetriever.h>
#include <media/IMediaRecorder.h>
#include <media/IRemoteDisplay.h>
#include <media/IStreamSource.h>
#include <media/MediaPlayerInterface.h>
#include <media/mediaplayer.h>
#include <android/IDataSource.h>
#include <gui/IGraphicBufferProducer.h>
#include <nuplayer/NuPlayerDriver.h>
#include <media/DataSource.h>
#include <media/stagefright/InterfaceUtils.h>
#include <utils/Log.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

#include "host_audio_sink.h"

#include <jni.h>
extern "C" void AndroDosMediaHostInit();
extern "C" JavaVM* AndroDosMediaJavaVm();   // jni/media_jni.cpp (null in the reference tool)
#ifdef _WIN32
#include "../../timer_resolution.h"
extern "C" int AndroDosMediaGuestDup(int fd);   // jni/guest_fd.cpp: an app descriptor as a C runtime one
#endif

namespace android {

// The player's AudioSink (audio_output.cpp in the engine; the reference tool
// gives its own).
sp<HostAudioSink> AndroDosCreateAudioSink(audio_session_t session);
// The recorder (jni/media_recorder.cpp in the engine; none in the reference tool).
sp<IMediaRecorder> AndroDosCreateMediaRecorder(const content::AttributionSourceState& client);
// The retriever (retriever/metadata_retriever.cpp in the engine; none in the reference tool).
sp<IMediaMetadataRetriever> AndroDosCreateMetadataRetriever();

// The Binder sides of the player interfaces: calls are direct here, no
// transaction ever arrives (binder/IInterface.h).
status_t BnMediaPlayerClient::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }
status_t BnMediaPlayer::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }
status_t BnMediaPlayerService::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

namespace {

// IMediaPlayerClient::notify is a oneway Binder call: the service's Client
// sends the player's events and goes on; the app's binder thread (attached
// to the VM, as every binder thread of an app is) delivers them in order to
// MediaPlayer::notify, which takes MediaPlayer's lock and calls into Java.
// The player raises events from inside calls the client makes with that
// lock held (NuPlayerDriver::stop sends MEDIA_STOPPED), so delivery must not
// be synchronous here either: one thread per player delivers them, in order.
// Event parcels (timed text) carry no data across this bridge (a native
// Parcel holds none), so an event arrives without one.
class EventThread {
public:
    static std::shared_ptr<EventThread> Start() {
        auto events = std::make_shared<EventThread>();
        std::thread([events] { events->run(); }).detach();
        return events;
    }
    void post(const sp<IMediaPlayerClient>& client, int msg, int ext1, int ext2) {
        // The player's events, as the service sends them (the media tests read them).
        if (mLogged < 400) {
            ++mLogged;
            std::fprintf(stderr, "ANDRODOS_MEDIA_PLAYER event=%d ext1=%d ext2=%d\n", msg, ext1, ext2);
            std::fflush(stderr);
        }
        std::lock_guard<std::mutex> guard(mLock);
        mQueue.push_back(Event{client, msg, ext1, ext2});
        mChanged.notify_all();
    }
    // The Client is gone: what was sent is still delivered, then the thread ends.
    void finish() {
        std::lock_guard<std::mutex> guard(mLock);
        mFinished = true;
        mChanged.notify_all();
    }

private:
    struct Event {
        sp<IMediaPlayerClient> client;
        int msg, ext1, ext2;
    };
    void run() {
        JavaVM* vm = AndroDosMediaJavaVm();
        JNIEnv* env = nullptr;
        JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>("binder:media-player"), nullptr};
        const bool attached = vm && vm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
        for (;;) {
            Event event;
            {
                std::unique_lock<std::mutex> guard(mLock);
                mChanged.wait(guard, [this] { return mFinished || !mQueue.empty(); });
                if (mQueue.empty()) break;
                event = mQueue.front();
                mQueue.pop_front();
            }
            event.client->notify(event.msg, event.ext1, event.ext2, nullptr);
            event.client.clear();
        }
        if (attached) vm->DetachCurrentThread();
    }
    std::mutex mLock;
    std::condition_variable mChanged;
    std::deque<Event> mQueue;
    bool mFinished = false;
    std::atomic<int> mLogged{0};
};

// MediaPlayerService::Client's role for one NuPlayer.
class Client : public BnMediaPlayer {
public:
    Client(const sp<IMediaPlayerClient>& client, audio_session_t session)
        : mClient(client), mAudioSessionId(session), mEvents(EventThread::Start()) {}
    ~Client() override {
        disconnect();
        mEvents->finish();
    }

    void disconnect() override {
        sp<MediaPlayerBase> player;
        {
            Mutex::Autolock lock(mLock);
            player = mPlayer;
            mPlayer.clear();
            mSink.clear();
            playing(false);
        }
        if (player != nullptr) {
            player->setNotifyCallback(nullptr);
            player->reset();
        }
    }

    status_t setDataSource(const sp<IMediaHTTPService>& httpService, const char* url,
                           const KeyedVector<String8, String8>* headers) override {
        if (!url) return BAD_VALUE;
        // A content:// URI is opened by the Java MediaPlayer (as a descriptor), never here.
        if (!strncmp(url, "content://", 10)) return INVALID_OPERATION;
        sp<MediaPlayerBase> player = create();
        if (player == nullptr) return NO_INIT;
        return player->setDataSource(httpService, url, headers);
    }

    status_t setDataSource(int fd, int64_t offset, int64_t length) override {
        // The descriptor the app passed (its libcore one) as one of this C
        // library, as the Binder driver gives the service a duplicate.
#ifdef _WIN32
        const int own = AndroDosMediaGuestDup(fd);
#else
        const int own = dup(fd);
#endif
        if (own < 0) return BAD_VALUE;
        struct stat sb{};
        if (fstat(own, &sb) != 0) { close(own); return UNKNOWN_ERROR; }
        // MediaPlayerService::Client::setDataSource's checks of the range.
        if (offset >= sb.st_size) { close(own); return BAD_VALUE; }
        if (offset + length > sb.st_size) length = sb.st_size - offset;
        sp<MediaPlayerBase> player = create();
        status_t err = player != nullptr ? player->setDataSource(own, offset, length) : NO_INIT;
        close(own);   // the player keeps its own duplicate
        return err;
    }

    status_t setDataSource(const sp<IStreamSource>& source) override {
        sp<MediaPlayerBase> player = create();
        return player != nullptr ? player->setDataSource(source) : NO_INIT;
    }
    status_t setDataSource(const sp<IDataSource>& source) override {
        sp<MediaPlayerBase> player = create();
        if (player == nullptr) return NO_INIT;
        sp<DataSource> dataSource = CreateDataSourceFromIDataSource(source);
        return dataSource != nullptr ? player->setDataSource(dataSource) : BAD_VALUE;
    }
    status_t setDataSource(const String8& rtpParams) override {
        sp<MediaPlayerBase> player = create();
        return player != nullptr ? player->setDataSource(rtpParams) : NO_INIT;
    }

    status_t setVideoSurfaceTexture(const sp<IGraphicBufferProducer>& producer) override {
        sp<MediaPlayerBase> player = current();
        const status_t result = player != nullptr ? player->setVideoSurfaceTexture(producer) : UNKNOWN_ERROR;
        std::fprintf(stderr, "ANDRODOS_MEDIA_PLAYER call=setVideoSurfaceTexture producer=%d host_queue=%d result=%d\n",
                     producer != nullptr ? 1 : 0, producer != nullptr && producer->isHostQueue() ? 1 : 0, result);
        std::fflush(stderr);
        return result;
    }
    status_t getBufferingSettings(BufferingSettings* buffering) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getBufferingSettings(buffering) : NO_INIT;
    }
    status_t setBufferingSettings(const BufferingSettings& buffering) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->setBufferingSettings(buffering) : NO_INIT;
    }
    status_t prepareAsync() override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->prepareAsync() : UNKNOWN_ERROR;
    }
    status_t start() override {
        sp<MediaPlayerBase> player = current();
        if (player == nullptr) return UNKNOWN_ERROR;
        setPlaying(true);
        const status_t result = player->start();
        if (result != OK) setPlaying(false);
        return result;
    }
    status_t stop() override {
        sp<MediaPlayerBase> player = current();
        if (player == nullptr) return UNKNOWN_ERROR;
        const status_t result = player->stop();
        setPlaying(false);
        return result;
    }
    status_t pause() override {
        sp<MediaPlayerBase> player = current();
        if (player == nullptr) return UNKNOWN_ERROR;
        const status_t result = player->pause();
        setPlaying(false);
        return result;
    }
    status_t isPlaying(bool* state) override {
        *state = false;
        sp<MediaPlayerBase> player = current();
        if (player == nullptr) return UNKNOWN_ERROR;
        *state = player->isPlaying();
        return OK;
    }
    status_t setPlaybackSettings(const AudioPlaybackRate& rate) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->setPlaybackSettings(rate) : UNKNOWN_ERROR;
    }
    status_t getPlaybackSettings(AudioPlaybackRate* rate) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getPlaybackSettings(rate) : UNKNOWN_ERROR;
    }
    status_t setSyncSettings(const AVSyncSettings& sync, float videoFpsHint) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->setSyncSettings(sync, videoFpsHint) : UNKNOWN_ERROR;
    }
    status_t getSyncSettings(AVSyncSettings* sync, float* videoFps) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getSyncSettings(sync, videoFps) : UNKNOWN_ERROR;
    }
    status_t seekTo(int msec, MediaPlayerSeekMode mode) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->seekTo(msec, mode) : UNKNOWN_ERROR;
    }
    status_t getCurrentPosition(int* msec) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getCurrentPosition(msec) : UNKNOWN_ERROR;
    }
    status_t getDuration(int* msec) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getDuration(msec) : UNKNOWN_ERROR;
    }
    status_t notifyAt(int64_t mediaTimeUs) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->notifyAt(mediaTimeUs) : UNKNOWN_ERROR;
    }
    status_t reset() override {
        sp<MediaPlayerBase> player = current();
        setPlaying(false);
        return player != nullptr ? player->reset() : UNKNOWN_ERROR;
    }
    status_t setAudioStreamType(audio_stream_type_t type) override {
        Mutex::Autolock lock(mLock);
        mStreamType = type;
        if (mSink != nullptr) mSink->setAudioStreamType(type);
        return OK;
    }
    status_t setLooping(int loop) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->setLooping(loop) : OK;
    }
    status_t setVolume(float left, float right) override {
        Mutex::Autolock lock(mLock);
        mLeftVolume = left;
        mRightVolume = right;
        if (mSink != nullptr) mSink->setVolume(left, right);
        return OK;
    }
    status_t setAuxEffectSendLevel(float) override { return OK; }   // no audio effects
    status_t attachAuxEffect(int effectId) override { return effectId ? BAD_VALUE : OK; }
    status_t setParameter(int key, const Parcel& request) override {
        // MediaPlayerService::Client::setAudioAttributes_l: the first value is
        // the usage (AudioAttributes.writeToParcel).
        if (key == KEY_PARAMETER_AUDIO_ATTRIBUTES) {
            request.setDataPosition(0);
            return setAudioStreamType(streamOf(static_cast<audio_usage_t>(request.readInt32())));
        }
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->setParameter(key, request) : UNKNOWN_ERROR;
    }
    status_t getParameter(int key, Parcel* reply) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->getParameter(key, reply) : UNKNOWN_ERROR;
    }
    status_t setRetransmitEndpoint(const struct sockaddr_in*) override { return INVALID_OPERATION; }
    status_t getRetransmitEndpoint(struct sockaddr_in*) override { return INVALID_OPERATION; }
    status_t setNextPlayer(const sp<IMediaPlayer>&) override { return INVALID_OPERATION; }
    media::VolumeShaper::Status applyVolumeShaper(const sp<media::VolumeShaper::Configuration>&,
                                                  const sp<media::VolumeShaper::Operation>&) override {
        return INVALID_OPERATION;   // the host AudioTrack has no volume shapers (MEDIA-HOST.md, milestone 1)
    }
    sp<media::VolumeShaper::State> getVolumeShaperState(int) override { return nullptr; }
    status_t prepareDrm(const uint8_t uuid[16], const Vector<uint8_t>& sessionId) override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->prepareDrm(uuid, sessionId) : INVALID_OPERATION;
    }
    status_t releaseDrm() override {
        sp<MediaPlayerBase> player = current();
        return player != nullptr ? player->releaseDrm() : INVALID_OPERATION;
    }
    status_t invoke(const Parcel& request, Parcel* reply) override {
        sp<MediaPlayerBase> player = current();
        if (player == nullptr) return UNKNOWN_ERROR;
        // BnMediaPlayer::onTransact(INVOKE)'s CHECK_INTERFACE: the request
        // starts with the interface token MediaPlayer.java wrote
        // (newRequest), which the transaction would consume before the
        // player reads the method id. A transaction is read from its start;
        // the app's Parcel is handed over as written (at its end).
        request.setDataPosition(0);
        if (!EnforceInterface(request)) return PERMISSION_DENIED;
        return player->invoke(request, reply);
    }
    status_t setMetadataFilter(const Parcel&) override { return OK; }
    status_t getMetadata(bool, bool, Parcel*) override { return OK; }
    status_t setOutputDevice(audio_port_handle_t) override { return OK; }
    status_t getRoutedDeviceIds(DeviceIdVector& deviceIds) override {
        deviceIds.clear();
        return OK;
    }
    status_t enableAudioDeviceCallback(bool) override { return OK; }

    void notify(int msg, int ext1, int ext2, const Parcel* obj) {
        sp<IMediaPlayerClient> client;
        {
            Mutex::Autolock lock(mLock);
            client = mClient;
            if (msg == MEDIA_PLAYBACK_COMPLETE || msg == MEDIA_ERROR) playing(false);
        }
        (void)obj;
        if (client != nullptr) mEvents->post(client, msg, ext1, ext2);
    }

private:
    // The player's events to the client (MediaPlayerService::Client::Listener).
    class Listener : public MediaPlayerBase::Listener {
    public:
        explicit Listener(const wp<Client>& client) : mClient(client) {}
        void notify(int msg, int ext1, int ext2, const Parcel* obj) override {
            if (sp<Client> client = mClient.promote()) client->notify(msg, ext1, ext2, obj);
        }
    private:
        wp<Client> mClient;
    };

    // Parcel::enforceInterface for IMediaPlayer, in libbinder's layout (the
    // engine's Java Parcel writes the token so): strict mode policy, work
    // source, the 'SYST' header, then the descriptor as a String16.
    static bool EnforceInterface(const Parcel& request) {
        static const char16_t kDescriptor[] = u"android.media.IMediaPlayer";
        constexpr int32_t kHeader = ('S' << 24) | ('Y' << 16) | ('S' << 8) | 'T';
        int32_t policy = 0, workSource = 0, header = 0, length = 0;
        if (request.readInt32(&policy) != OK || request.readInt32(&workSource) != OK || request.readInt32(&header) != OK ||
            header != kHeader || request.readInt32(&length) != OK) {
            return false;
        }
        const int32_t expected = static_cast<int32_t>(sizeof(kDescriptor) / sizeof(char16_t)) - 1;
        if (length != expected) return false;
        char16_t text[sizeof(kDescriptor) / sizeof(char16_t)];
        return request.read(text, sizeof(text)) == OK && std::memcmp(text, kDescriptor, sizeof(text)) == 0;
    }

    // From start to pause, stop, reset, the end or an error: NuPlayer's loopers
    // wait with 1 ms ticks (timer_resolution.h).
    void setPlaying(bool on) {
        Mutex::Autolock lock(mLock);
        playing(on);
    }
    void playing(bool on) {   // with mLock held
#ifdef _WIN32
        mTicks.set(on);
#else
        (void)on;
#endif
    }

    // The stream of a usage (audio policy's default strategies), as far as a player asks.
    static audio_stream_type_t streamOf(audio_usage_t usage) {
        switch (usage) {
            case AUDIO_USAGE_ALARM: return AUDIO_STREAM_ALARM;
            case AUDIO_USAGE_NOTIFICATION_TELEPHONY_RINGTONE: return AUDIO_STREAM_RING;
            case AUDIO_USAGE_NOTIFICATION:
            case AUDIO_USAGE_NOTIFICATION_COMMUNICATION_REQUEST:
            case AUDIO_USAGE_NOTIFICATION_COMMUNICATION_INSTANT:
            case AUDIO_USAGE_NOTIFICATION_COMMUNICATION_DELAYED:
            case AUDIO_USAGE_NOTIFICATION_EVENT: return AUDIO_STREAM_NOTIFICATION;
            default: return AUDIO_STREAM_MUSIC;
        }
    }
    sp<MediaPlayerBase> current() {
        Mutex::Autolock lock(mLock);
        return mPlayer;
    }
    // MediaPlayerService::Client::setDataSource_pre: a new player (NuPlayer,
    // MediaPlayerFactory's choice), its listener and its AudioSink.
    sp<MediaPlayerBase> create() {
        AndroDosMediaHostInit();
        disconnect();
        sp<MediaPlayerBase> player = new NuPlayerDriver(getpid());
        if (player->initCheck() != OK) return nullptr;
        player->setNotifyCallback(new Listener(this));
        // MediaPlayerService::Client::createPlayer: a software player gets the AudioSink.
        sp<HostAudioSink> sink;
        if (!player->hardwareOutput()) {
            sink = AndroDosCreateAudioSink(mAudioSessionId);
            static_cast<MediaPlayerInterface*>(player.get())->setAudioSink(sink);
        }
        Mutex::Autolock lock(mLock);
        mSink = sink;
        if (sink != nullptr) {
            sink->setAudioStreamType(mStreamType);
            sink->setVolume(mLeftVolume, mRightVolume);
        }
        mPlayer = player;
        return player;
    }

    Mutex mLock;
    sp<IMediaPlayerClient> mClient;
    sp<MediaPlayerBase> mPlayer;
    sp<HostAudioSink> mSink;
    audio_session_t mAudioSessionId;
    audio_stream_type_t mStreamType = AUDIO_STREAM_MUSIC;
    float mLeftVolume = 1.0f, mRightVolume = 1.0f;
    std::shared_ptr<EventThread> mEvents;
#ifdef _WIN32
    androdos::media::TimerResolution mTicks;
#endif
};

class HostMediaPlayerService : public BnMediaPlayerService {
public:
    sp<IMediaRecorder> createMediaRecorder(const content::AttributionSourceState& client) override {
        return AndroDosCreateMediaRecorder(client);
    }
    sp<IMediaMetadataRetriever> createMetadataRetriever() override { return AndroDosCreateMetadataRetriever(); }
    sp<IMediaPlayer> create(const sp<IMediaPlayerClient>& client, audio_session_t audioSessionId,
                            const content::AttributionSourceState&) override {
        return new Client(client, audioSessionId);
    }
    sp<IMediaCodecList> getCodecList() const override { return nullptr; }
    sp<IRemoteDisplay> listenForRemoteDisplay(const String16&, const sp<IRemoteDisplayClient>&, const String8&) override {
        return nullptr;
    }
    void addBatteryData(uint32_t) override {}
    status_t pullBatteryData(Parcel*) override { return INVALID_OPERATION; }
};

}  // namespace

// IMediaDeathNotifier (libmedia's IMediaDeathNotifier.cpp looks the service
// up in servicemanager and watches it die): the in-process service, which
// cannot die.
Mutex IMediaDeathNotifier::sServiceLock;
sp<IMediaPlayerService> IMediaDeathNotifier::sMediaPlayerService;
sp<IMediaDeathNotifier::DeathNotifier> IMediaDeathNotifier::sDeathNotifier;
SortedVector<wp<IMediaDeathNotifier>> IMediaDeathNotifier::sObitRecipients;

const sp<IMediaPlayerService> IMediaDeathNotifier::getMediaPlayerService() {
    Mutex::Autolock lock(sServiceLock);
    if (sMediaPlayerService == nullptr) sMediaPlayerService = new HostMediaPlayerService();
    return sMediaPlayerService;
}
void IMediaDeathNotifier::addObitRecipient(const wp<IMediaDeathNotifier>& recipient) {
    Mutex::Autolock lock(sServiceLock);
    sObitRecipients.add(recipient);
}
void IMediaDeathNotifier::removeObitRecipient(const wp<IMediaDeathNotifier>& recipient) {
    Mutex::Autolock lock(sServiceLock);
    sObitRecipients.remove(recipient);
}
IMediaDeathNotifier::DeathNotifier::~DeathNotifier() {}
void IMediaDeathNotifier::DeathNotifier::binderDied(const wp<IBinder>&) {}

}  // namespace android
