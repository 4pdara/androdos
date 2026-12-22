// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The camera's way into an ImageReader (image_reader.cpp): its pictures are
// NV21 or a JPEG file, which the compositor's queues (32-bit pixels) do not
// carry. context: AndroDosNativeWindowBridge.image_context of the queue, valid
// while the caller refers to the queue.
#pragma once
#include <jni.h>
#include <cstddef>
#include <cstdint>
#include <vector>

struct AndroDosImageFormat {int width,height,hal_format,dataspace;uint64_t usage;};
void AndroDosImageFormatOf(void* context,AndroDosImageFormat*);
// 1 if the reader took the picture; 0 when it is closed, holds and waits for
// all it may, or has another format. NV21 of width x height (both even).
int AndroDosImagePostNv21(JNIEnv*,void* context,const uint8_t* nv21,int width,int height,int64_t time_ns);
// A JPEG file, for a reader of ImageFormat.JPEG.
int AndroDosImagePostJpeg(JNIEnv*,void* context,const uint8_t* file,size_t size,int64_t time_ns);
// NV21 to Android's YV12: three planes, rows and chroma rows a multiple of 16 bytes.
void AndroDosNv21ToYv12(const uint8_t* nv21,int width,int height,std::vector<uint8_t>& out);
