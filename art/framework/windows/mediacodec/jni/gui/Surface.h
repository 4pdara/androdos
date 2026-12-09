#pragma once
// libgui's Surface as the media JNI names it: an ANativeWindow over an
// IGraphicBufferProducer (a host producer on the compositor's queue,
// jni/host_surface.h). Pictures are queued by the host MediaCodec, not
// through this window: it refuses every operation but one. The scaling mode
// NuPlayer sets (MediaPlayer.setVideoScalingMode) is accepted when it is
// scale-to-window, what the host renderer does (it scales each picture to
// the queue's size); cropping to the window is refused.
#include <cerrno>
#include <cstdarg>
#include <gui/IGraphicBufferProducer.h>
#include <system/window.h>
#include <utils/RefBase.h>
namespace android {
class Surface : public ANativeWindow, public RefBase {
public:
    explicit Surface(const sp<IGraphicBufferProducer>& producer, bool controlledByApp = false)
        : mProducer(producer) {
        (void)controlledByApp;
        ANativeWindow::perform = &Perform;
        ANativeWindow::query = &RefuseQuery;
    }
    sp<IGraphicBufferProducer> getIGraphicBufferProducer() const { return mProducer; }
    // References are RefBase's (ANativeWindow's helpers are for C users), as
    // in libgui's ANativeObjectBase.
    using RefBase::incStrong;
    using RefBase::decStrong;
private:
    static int Perform(ANativeWindow*, int operation, ...) {
        if (operation != NATIVE_WINDOW_SET_SCALING_MODE) return -ENOSYS;
        va_list arguments;
        va_start(arguments, operation);
        const int mode = va_arg(arguments, int);
        va_end(arguments);
        return mode == NATIVE_WINDOW_SCALING_MODE_SCALE_TO_WINDOW ? 0 : -ENOSYS;
    }
    static int RefuseQuery(const ANativeWindow*, int, int*) { return -ENOSYS; }
    sp<IGraphicBufferProducer> mProducer;
};
}  // namespace android
