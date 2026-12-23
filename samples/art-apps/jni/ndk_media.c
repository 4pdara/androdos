// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libmediandk.so, as real apps' native code calls it (Ndk.java): formats, a sound through the
// extractor and a decoder, pictures through an encoder's file and a video decoder into an
// image reader, and what a device without a codec or a DRM scheme answers.
#define _GNU_SOURCE
#include <stdbool.h>
#include <android/bitmap.h>
#include <android/data_space.h>
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaCrypto.h>
#include <media/NdkMediaDataSource.h>
#include <media/NdkMediaDrm.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaMuxer.h>
#include <pthread.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "ndk.h"

CHECK(format) {
    (void)c;
    if(strcmp(AMEDIAFORMAT_KEY_MIME,"mime") || strcmp(AMEDIAFORMAT_KEY_WIDTH,"width") || strcmp(AMEDIAFORMAT_KEY_CSD_0,"csd-0") || strcmp(AMEDIACODEC_KEY_VIDEO_BITRATE,"video-bitrate"))FAIL("keys");
    void* library=dlopen("libmediandk.so",RTLD_NOW);
    const char** key=library?dlsym(library,"AMEDIAFORMAT_KEY_WIDTH"):NULL;
    if(!key || *key!=AMEDIAFORMAT_KEY_WIDTH || dlsym(library,"AMediaCodec_noSuchFunction"))FAIL("dlsym");
    AMediaFormat *f=AMediaFormat_new(),*copy=AMediaFormat_new();
    const uint8_t csd[]={1,0,2,3};
    AMediaFormat_setString(f,AMEDIAFORMAT_KEY_MIME,"video/test");AMediaFormat_setInt32(f,AMEDIAFORMAT_KEY_WIDTH,640);
    AMediaFormat_setInt64(f,AMEDIAFORMAT_KEY_DURATION,1ll<<40);AMediaFormat_setFloat(f,AMEDIAFORMAT_KEY_FRAME_RATE,29.5f);
    AMediaFormat_setDouble(f,"exact",0.1);AMediaFormat_setSize(f,"size",77);
    AMediaFormat_setRect(f,AMEDIAFORMAT_KEY_DISPLAY_CROP,1,2,3,4);AMediaFormat_setBuffer(f,AMEDIAFORMAT_KEY_CSD_0,csd,sizeof csd);
    if(AMediaFormat_copy(copy,f))FAIL("copy");
    AMediaFormat_delete(f);
    const char* mime=NULL;int32_t width=0,l=0,t=0,r=0,b=0;int64_t duration=0;float rate=0;double exact=0;size_t size=0,length=0;void* data=NULL;
    if(!AMediaFormat_getString(copy,AMEDIAFORMAT_KEY_MIME,&mime) || strcmp(mime,"video/test") || !AMediaFormat_getInt32(copy,AMEDIAFORMAT_KEY_WIDTH,&width) || width!=640 ||
        !AMediaFormat_getInt64(copy,AMEDIAFORMAT_KEY_DURATION,&duration) || duration!=1ll<<40 || !AMediaFormat_getFloat(copy,AMEDIAFORMAT_KEY_FRAME_RATE,&rate) || rate!=29.5f ||
        !AMediaFormat_getDouble(copy,"exact",&exact) || exact!=0.1 || !AMediaFormat_getSize(copy,"size",&size) || size!=77 ||
        !AMediaFormat_getRect(copy,AMEDIAFORMAT_KEY_DISPLAY_CROP,&l,&t,&r,&b) || l!=1 || t!=2 || r!=3 || b!=4 ||
        !AMediaFormat_getBuffer(copy,AMEDIAFORMAT_KEY_CSD_0,&data,&length) || length!=sizeof csd || memcmp(data,csd,length))FAIL("values: %s",AMediaFormat_toString(copy));
    if(AMediaFormat_getInt32(copy,AMEDIAFORMAT_KEY_HEIGHT,&width) || !strstr(AMediaFormat_toString(copy),"video/test"))FAIL("text: %s",AMediaFormat_toString(copy));
    AMediaFormat_clear(copy);if(AMediaFormat_getInt32(copy,AMEDIAFORMAT_KEY_WIDTH,&width))FAIL("clear");
    AMediaFormat_delete(copy);
    // What does not exist here.
    static const uint8_t kWidevine[16]={0xed,0xef,0x8b,0xa9,0x79,0xd6,0x4a,0xce,0xa3,0xc8,0x27,0xdc,0xd5,0x1d,0x21,0xed};
    if(AMediaCodec_createDecoderByType("video/no-such-type") || AMediaCodec_createCodecByName("no.such.codec"))FAIL("a codec that does not exist");
    if(AMediaDrm_isCryptoSchemeSupported(kWidevine,NULL)!=!!AMediaDrm_createByUUID(kWidevine) || AMediaCrypto_new(kWidevine,NULL,0))FAIL("DRM");
    return NULL;
}

// A WAV file: 4000 samples of 16 bits at 8000 Hz.
enum {kSamples=4000,kWav=44+2*kSamples};
static int16_t sample(int i){return (int16_t)(i*37-9000);}
static void put(uint8_t* at,uint32_t value,int bytes){while(bytes--){*at++=(uint8_t)value;value>>=8;}}
static void make_wav(uint8_t* w) {
    memcpy(w,"RIFF----WAVEfmt ",16);put(w+4,kWav-8,4);put(w+16,16,4);put(w+20,1,2);put(w+22,1,2);put(w+24,8000,4);put(w+28,16000,4);put(w+32,2,2);put(w+34,16,2);
    memcpy(w+36,"data",4);put(w+40,2*kSamples,4);for(int i=0;i<kSamples;++i)put(w+44+2*i,(uint16_t)sample(i),2);
}
static ssize_t wav_read(void* wav,off64_t offset,void* to,size_t size) {
    if(offset>=kWav)return -1;
    if(size>(size_t)(kWav-offset))size=(size_t)(kWav-offset);
    memcpy(to,(uint8_t*)wav+offset,size);return (ssize_t)size;
}
static ssize_t wav_size(void* wav){(void)wav;return kWav;}
static void wav_close(void* wav){(void)wav;}
// The samples of the first track through its decoder; how many are right in out, or a negative step.
static int decode(AMediaExtractor* x,int* wrong) {
    if(AMediaExtractor_getTrackCount(x)!=1)return -1;
    AMediaFormat* f=AMediaExtractor_getTrackFormat(x,0);const char* mime=NULL;int32_t rate=0;
    if(!AMediaFormat_getString(f,AMEDIAFORMAT_KEY_MIME,&mime) || !AMediaFormat_getInt32(f,AMEDIAFORMAT_KEY_SAMPLE_RATE,&rate) || rate!=8000)return -2;
    AMediaCodec* codec=AMediaCodec_createDecoderByType(mime);if(!codec)return -3;
    if(AMediaExtractor_selectTrack(x,0) || AMediaCodec_configure(codec,f,NULL,NULL,0) || AMediaCodec_start(codec))return -4;
    AMediaFormat_delete(f);
    int total=0;bool sent=false;
    for(int turn=0;turn<2000;++turn) {
        const ssize_t in=sent?-1:AMediaCodec_dequeueInputBuffer(codec,5000);
        if(in>=0) {
            size_t room=0;uint8_t* to=AMediaCodec_getInputBuffer(codec,(size_t)in,&room);
            const ssize_t got=AMediaExtractor_readSampleData(x,to,room);
            sent=got<0;
            if(AMediaCodec_queueInputBuffer(codec,(size_t)in,0,sent?0:(size_t)got,sent?0:(uint64_t)AMediaExtractor_getSampleTime(x),sent?AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM:0))return -5;
            AMediaExtractor_advance(x);
        }
        AMediaCodecBufferInfo info;const ssize_t out=AMediaCodec_dequeueOutputBuffer(codec,&info,5000);
        if(out<0)continue;
        size_t size=0;const uint8_t* from=AMediaCodec_getOutputBuffer(codec,(size_t)out,&size);
        for(int i=0;i+1<info.size;i+=2,++total)*wrong+=total>=kSamples || (int16_t)(from[info.offset+i]|from[info.offset+i+1]<<8)!=sample(total);
        AMediaCodec_releaseOutputBuffer(codec,(size_t)out,false);
        if(info.flags&AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)break;
    }
    AMediaCodec_stop(codec);return AMediaCodec_delete(codec)?-6:total;
}
CHECK(audio) {
    (void)c;
    static uint8_t wav[kWav];make_wav(wav);
    // From a file that begins with something else.
    const int fd=memfd_create("wav",0);if(fd<0 || write(fd,"before",6)!=6 || write(fd,wav,kWav)!=kWav)FAIL("file");
    AMediaExtractor* x=AMediaExtractor_new();int wrong=0;
    int r=AMediaExtractor_setDataSourceFd(x,fd,6,kWav);if(r)FAIL("setDataSourceFd %d",r);
    close(fd);
    if((r=decode(x,&wrong))!=kSamples || wrong)FAIL("%d samples, %d wrong",r,wrong);
    AMediaExtractor_delete(x);
    if((r=AMediaExtractor_setDataSourceFd(x=AMediaExtractor_new(),987,0,100))==AMEDIA_OK)FAIL("a closed descriptor");
    AMediaExtractor_delete(x);
    // From the app's own functions.
    AMediaDataSource* source=AMediaDataSource_new();
    AMediaDataSource_setUserdata(source,wav);AMediaDataSource_setReadAt(source,wav_read);AMediaDataSource_setGetSize(source,wav_size);AMediaDataSource_setClose(source,wav_close);
    x=AMediaExtractor_new();
    if((r=AMediaExtractor_setDataSourceCustom(x,source)))FAIL("setDataSourceCustom %d",r);
    if((r=decode(x,&wrong))!=kSamples || wrong)FAIL("own source: %d samples, %d wrong",r,wrong);
    AMediaExtractor_delete(x);AMediaDataSource_delete(source);return NULL;
}

struct seen {pthread_mutex_t lock;pthread_cond_t changed;int images,inputs,index,rendered,errors;bool formatted;};
static bool wait_for(struct seen* s,const int* value,int least) {
    struct timespec end;clock_gettime(CLOCK_REALTIME,&end);end.tv_sec+=20;
    pthread_mutex_lock(&s->lock);
    int r=0;while(*value<least && !r)r=pthread_cond_timedwait(&s->changed,&s->lock,&end);
    pthread_mutex_unlock(&s->lock);return !r;
}
static void count(struct seen* s,int* value){pthread_mutex_lock(&s->lock);++*value;pthread_cond_broadcast(&s->changed);pthread_mutex_unlock(&s->lock);}
static void on_image(void* context,AImageReader* reader){(void)reader;struct seen* s=context;count(s,&s->images);}

// Draws gray into a reader's window and reads it back.
static const char* read_back(int32_t format,int32_t planes) {
    static char text[128];struct seen s={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
    AImageReader* reader=NULL;ANativeWindow* window=NULL;AImage* image=NULL;ANativeWindow_Buffer b;
    AImageReader_ImageListener listener={&s,on_image};
    #define WRONG(...) do{snprintf(text,sizeof text,__VA_ARGS__);return text;}while(0)
    if(AImageReader_new(16,8,format,2,&reader) || AImageReader_setImageListener(reader,&listener) || AImageReader_getWindow(reader,&window) || !window)WRONG("reader");
    if(AImageReader_acquireNextImage(reader,&image)!=AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE || image)WRONG("an image before the first");
    if(ANativeWindow_setBuffersGeometry(window,16,8,AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) || ANativeWindow_lock(window,&b,NULL))WRONG("lock");
    for(int y=0;y<8;++y)for(int x=0;x<16;++x){uint8_t* p=(uint8_t*)b.bits+4*(y*b.stride+x);p[0]=p[1]=p[2]=200;p[3]=255;}
    if(ANativeWindow_unlockAndPost(window) || !wait_for(&s,&s.images,1) || AImageReader_acquireLatestImage(reader,&image))WRONG("no image");
    int32_t width=0,height=0,n=0,row=0,pixel=0;int64_t time=0;AImageCropRect crop;uint8_t* data=NULL;int length=0;
    if(AImage_getWidth(image,&width) || AImage_getHeight(image,&height) || width!=16 || height!=8 || AImage_getNumberOfPlanes(image,&n) || n!=planes)WRONG("%dx%d, %d planes",width,height,n);
    if(AImage_getTimestamp(image,&time) || time<=0 || AImage_getCropRect(image,&crop) || crop.right!=16 || crop.bottom!=8)WRONG("time or crop");
    if(AImage_getPlaneData(image,0,&data,&length) || AImage_getPlaneRowStride(image,0,&row) || AImage_getPlanePixelStride(image,0,&pixel) || length<7*row+16*pixel)WRONG("plane 0");
    const int gray=data[7*row+15*pixel];
    if(planes==1?gray!=200:gray<170 || gray>205)WRONG("pixel %d",gray);
    if(planes==3 && (AImage_getPlaneData(image,1,&data,&length) || data[0]<126 || data[0]>130))WRONG("chroma");
    if(AImage_getPlaneData(image,planes,&data,&length)!=AMEDIA_ERROR_INVALID_PARAMETER)WRONG("a plane too many");
    // The same picture as a hardware buffer.
    AHardwareBuffer* buffer=NULL;AHardwareBuffer_Desc d;AHardwareBuffer_Planes p;
    if(AImage_getHardwareBuffer(image,&buffer) || !buffer)WRONG("hardware buffer");
    AHardwareBuffer_describe(buffer,&d);
    if(d.width!=16 || d.height!=8 || AHardwareBuffer_lockPlanes(buffer,AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,-1,NULL,&p) || (int)p.planeCount!=planes)WRONG("buffer %ux%u",d.width,d.height);
    if(((uint8_t*)p.planes[0].data)[7*p.planes[0].rowStride+15*p.planes[0].pixelStride]!=gray)WRONG("buffer's pixel");
    AHardwareBuffer_unlock(buffer,NULL);
    AImage_delete(image);AImageReader_delete(reader);return NULL;
}
CHECK(images) {
    (void)c;
    const char* wrong=read_back(AIMAGE_FORMAT_RGBA_8888,1);if(wrong)FAIL("RGBA: %s",wrong);
    if((wrong=read_back(AIMAGE_FORMAT_YUV_420_888,3)))FAIL("YUV: %s",wrong);
    AImageReader* reader=NULL;
    if(AImageReader_new(0,8,AIMAGE_FORMAT_RGBA_8888,2,&reader)!=AMEDIA_ERROR_INVALID_PARAMETER || reader)FAIL("a reader without pixels");
    return NULL;
}

struct frame {uint8_t data[8192];size_t size;};
static bool keep(void* context,const void* data,size_t size) {
    struct frame* to=context;if(to->size+size>sizeof to->data)return false;
    memcpy(to->data+to->size,data,size);to->size+=size;return true;
}
static void on_input(AMediaCodec* codec,void* context,int32_t index) {
    (void)codec;struct seen* s=context;pthread_mutex_lock(&s->lock);if(!s->inputs++)s->index=index;pthread_cond_broadcast(&s->changed);pthread_mutex_unlock(&s->lock);
}
static void on_output(AMediaCodec* codec,void* context,int32_t index,AMediaCodecBufferInfo* info) {
    struct seen* s=context;const bool shown=info->presentationTimeUs==40000;
    AMediaCodec_releaseOutputBuffer(codec,(size_t)index,shown);if(shown)count(s,&s->rendered);
}
static void on_format(AMediaCodec* codec,void* context,AMediaFormat* format) {
    (void)codec;int32_t width=0;AMediaFormat_getInt32(format,AMEDIAFORMAT_KEY_WIDTH,&width);((struct seen*)context)->formatted=width==64;AMediaFormat_delete(format);
}
static void on_error(AMediaCodec* codec,void* context,media_status_t error,int32_t action,const char* detail) {
    (void)codec;(void)error;(void)action;(void)detail;struct seen* s=context;count(s,&s->errors);
}
// video: a VP8 key frame (what a lossy WebP file holds) into a WebM file at path, out of it, and
// through a decoder into an image reader.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_video(JNIEnv* env,jclass c,jstring path) {
    (void)c;
    static uint8_t red[64*64*4];for(int i=0;i<64*64;++i){red[4*i]=220;red[4*i+1]=30;red[4*i+2]=40;red[4*i+3]=255;}
    const AndroidBitmapInfo info={64,64,256,ANDROID_BITMAP_FORMAT_RGBA_8888,ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE};
    static struct frame webp;webp.size=0;
    if(AndroidBitmap_compress(&info,ADATASPACE_SRGB,red,ANDROID_BITMAP_COMPRESS_FORMAT_WEBP_LOSSY,90,&webp,keep))FAIL("compress");
    size_t at=12;while(at+8<webp.size && memcmp(webp.data+at,"VP8 ",4))at+=8+((webp.data[at+4]|(size_t)webp.data[at+5]<<8|(size_t)webp.data[at+6]<<16)+1)/2*2;
    if(at+8>=webp.size)FAIL("no VP8 frame in %zu bytes",webp.size);
    const uint8_t* key=webp.data+at+8;const size_t length=webp.data[at+4]|(size_t)webp.data[at+5]<<8|(size_t)webp.data[at+6]<<16;
    const char* name=(*env)->GetStringUTFChars(env,path,NULL);const int fd=open(name,O_RDWR|O_CREAT|O_TRUNC,0600);if(fd<0)FAIL("open");
    AMediaMuxer* muxer=AMediaMuxer_new(fd,AMEDIAMUXER_OUTPUT_FORMAT_WEBM);if(!muxer)FAIL("muxer");
    AMediaFormat* f=AMediaFormat_new();AMediaFormat_setString(f,AMEDIAFORMAT_KEY_MIME,"video/x-vnd.on2.vp8");
    AMediaFormat_setInt32(f,AMEDIAFORMAT_KEY_WIDTH,64);AMediaFormat_setInt32(f,AMEDIAFORMAT_KEY_HEIGHT,64);
    int r=(int)AMediaMuxer_addTrack(muxer,f);if(r || (r=AMediaMuxer_start(muxer)))FAIL("track or start %d",r);
    for(int i=0;i<3;++i) {
        const AMediaCodecBufferInfo sample={0,(int32_t)length,i*40000,AMEDIACODEC_BUFFER_FLAG_KEY_FRAME};
        if((r=AMediaMuxer_writeSampleData(muxer,0,key,&sample)))FAIL("write %d",r);
    }
    if((r=AMediaMuxer_stop(muxer)) || AMediaMuxer_delete(muxer))FAIL("stop %d",r);
    AMediaFormat_delete(f);
    // Android's takes URLs only; a file goes by its descriptor.
    AMediaExtractor* x=AMediaExtractor_new();r=AMediaExtractor_setDataSource(x,name);(*env)->ReleaseStringUTFChars(env,path,name);
    if(r!=AMEDIA_ERROR_UNSUPPORTED)FAIL("a path: %d",r);
    AMediaExtractor_delete(x);x=AMediaExtractor_new();
    r=AMediaExtractor_setDataSourceFd(x,fd,0,lseek(fd,0,SEEK_END));close(fd);
    if(r || AMediaExtractor_getTrackCount(x)!=1 || AMediaExtractor_selectTrack(x,0))FAIL("extractor %d",r);
    f=AMediaExtractor_getTrackFormat(x,0);const char* mime=NULL;
    if(!AMediaFormat_getString(f,AMEDIAFORMAT_KEY_MIME,&mime) || strcmp(mime,"video/x-vnd.on2.vp8"))FAIL("track %s",AMediaFormat_toString(f));

    struct seen s={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
    AImageReader* reader=NULL;ANativeWindow* window=NULL;AImageReader_ImageListener listener={&s,on_image};
    if(AImageReader_new(64,64,AIMAGE_FORMAT_RGBA_8888,2,&reader) || AImageReader_setImageListener(reader,&listener) || AImageReader_getWindow(reader,&window))FAIL("reader");
    AMediaCodec* codec=AMediaCodec_createDecoderByType(mime);if(!codec)FAIL("no VP8 decoder");
    const AMediaCodecOnAsyncNotifyCallback callbacks={on_input,on_output,on_format,on_error};
    if((r=AMediaCodec_setAsyncNotifyCallback(codec,callbacks,&s)) || (r=AMediaCodec_configure(codec,f,window,NULL,0)) || (r=AMediaCodec_start(codec)))FAIL("configure or start %d",r);
    AMediaFormat_delete(f);
    if(!wait_for(&s,&s.inputs,1))FAIL("no input buffer");
    size_t room=0;uint8_t* to=AMediaCodec_getInputBuffer(codec,(size_t)s.index,&room);
    AMediaExtractor_advance(x);
    if(AMediaExtractor_getSampleTime(x)!=40000)FAIL("time %lld",(long long)AMediaExtractor_getSampleTime(x));
    const ssize_t got=AMediaExtractor_readSampleData(x,to,room);
    if(got!=(ssize_t)length || memcmp(to,key,length))FAIL("sample of %zd bytes",got);
    if((r=AMediaCodec_queueInputBuffer(codec,(size_t)s.index,0,length,40000,0)))FAIL("queue %d",r);
    if(!wait_for(&s,&s.rendered,1) || !wait_for(&s,&s.images,1) || s.errors || !s.formatted)FAIL("rendered %d, images %d, errors %d, format %d",s.rendered,s.images,s.errors,s.formatted);
    AImage* image=NULL;uint8_t* pixels=NULL;int size=0,row=0;
    if(AImageReader_acquireNextImage(reader,&image) || AImage_getPlaneData(image,0,&pixels,&size) || AImage_getPlaneRowStride(image,0,&row))FAIL("image");
    const uint8_t* p=pixels+32*row+32*4;
    if(p[0]<200 || p[0]>240 || p[1]<10 || p[1]>50 || p[2]<20 || p[2]>60)FAIL("decoded %u %u %u",p[0],p[1],p[2]);
    AImage_delete(image);AMediaCodec_stop(codec);AMediaCodec_delete(codec);AMediaExtractor_delete(x);AImageReader_delete(reader);
    return NULL;
}
