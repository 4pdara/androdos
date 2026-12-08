#pragma once
// core/jni's android.view.Surface bridge for the media JNI. A codec's
// output or input Surface needs a native BufferQueue producer (libgui); the
// engine's Surfaces (framework_surface.cpp) are not codec targets yet (video
// is media milestone 3), so a Java Surface gives the media JNI no native
// Surface and none can be made for an input surface.
#include <jni.h>
#include <gui/Surface.h>
namespace android {
sp<Surface> android_view_Surface_getSurface(JNIEnv* env, jobject surfaceObj);
jobject android_view_Surface_createFromIGraphicBufferProducer(JNIEnv* env, const sp<IGraphicBufferProducer>& bufferProducer);
bool android_view_Surface_isInstanceOf(JNIEnv* env, jobject obj);
}  // namespace android
