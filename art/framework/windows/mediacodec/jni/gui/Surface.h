#pragma once
// libgui's Surface as the media JNI names it: an ANativeWindow over an
// IGraphicBufferProducer. No codec output surfaces exist in this milestone
// (android_runtime/android_view_Surface.h), and an ANativeWindow made here
// refuses every operation.
#include <cerrno>
#include <gui/IGraphicBufferProducer.h>
#include <system/window.h>
#include <utils/RefBase.h>
namespace android {
class Surface : public ANativeWindow, public virtual RefBase {
public:
    explicit Surface(const sp<IGraphicBufferProducer>& producer, bool controlledByApp = false)
        : mProducer(producer) {
        (void)controlledByApp;
        ANativeWindow::perform = &Refuse;
        ANativeWindow::query = &RefuseQuery;
    }
    sp<IGraphicBufferProducer> getIGraphicBufferProducer() const { return mProducer; }
    // References are RefBase's (ANativeWindow's helpers are for C users), as
    // in libgui's ANativeObjectBase.
    using RefBase::incStrong;
    using RefBase::decStrong;
private:
    static int Refuse(ANativeWindow*, int, ...) { return -ENOSYS; }
    static int RefuseQuery(const ANativeWindow*, int, int*) { return -ENOSYS; }
    sp<IGraphicBufferProducer> mProducer;
};
}  // namespace android
