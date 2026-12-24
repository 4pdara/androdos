// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The camera's way into an ImageReader (image_reader.cpp) or a video
// encoder's input Surface (mediacodec/encoder/video_input.cpp): its pictures
// are NV21 or a JPEG file, which the compositor's queues (32-bit pixels) do
// not carry. context: AndroDosNativeWindowBridge.image_context of the queue,
// an AndroDosPictureTaker, valid while the caller refers to the queue.
#pragma once
#include <jni.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct AndroDosImageFormat {int width,height,hal_format,dataspace;uint64_t usage;};
// What the context of every queue made with image_create is.
class AndroDosPictureTaker {
public:
    virtual ~AndroDosPictureTaker()=default;
    virtual void format(AndroDosImageFormat*)=0;
    virtual int nv21(JNIEnv*,const uint8_t* nv21,int width,int height,int64_t time_ns)=0;
    virtual int jpeg(JNIEnv*,const uint8_t* file,size_t size,int64_t time_ns)=0;
    // Whether a producer waits for it: then nobody paces the producer's frames.
    virtual bool waits() const {return false;}
};
// The time a producer gives the frame it posts next on this thread
// (eglPresentationTimeANDROID, nanoseconds; -1 none), and what the taker of
// that frame reads: the given time, or the one it came at.
void AndroDosSetPictureTime(int64_t time_ns);
int64_t AndroDosPictureTime(int64_t arrived_ns);
void AndroDosImageFormatOf(void* context,AndroDosImageFormat*);
// 1 if the reader took the picture; 0 when it is closed, holds and waits for
// all it may, or has another format. NV21 of width x height (both even).
int AndroDosImagePostNv21(JNIEnv*,void* context,const uint8_t* nv21,int width,int height,int64_t time_ns);
// A JPEG file, for a reader of ImageFormat.JPEG.
int AndroDosImagePostJpeg(JNIEnv*,void* context,const uint8_t* file,size_t size,int64_t time_ns);
// A frame (BGRA, premultiplied) in a reader's format; false for a format or a size it cannot have.
bool AndroDosImageFromBgra(int hal_format,const uint32_t* bgra,int width,int height,std::vector<uint8_t>& out);
// Where a plane of a reader's picture lies in its bytes; false for a plane it does not have.
struct AndroDosImagePlaneAt {size_t start,size,row;int pixel;};
bool AndroDosImagePlane(int hal_format,int width,int height,size_t bytes,int index,AndroDosImagePlaneAt* out);
// NV21 to Android's YV12: three planes, rows and chroma rows a multiple of 16 bytes.
void AndroDosNv21ToYv12(const uint8_t* nv21,int width,int height,std::vector<uint8_t>& out);
// A reader's picture as a hardware buffer with the usage (the caller's reference), null when none can
// be made. A picture of one plane is used where it lies, and kept as long as the buffer is; the
// planes of a YUV picture are copied. Each call makes another buffer, with an id of its own: an app
// may keep what it made of a buffer (a texture) by the id.
struct AHardwareBuffer;
AHardwareBuffer* AndroDosImageBuffer(int hal_format,int width,int height,const std::shared_ptr<std::vector<uint8_t>>& bytes,uint64_t usage);
