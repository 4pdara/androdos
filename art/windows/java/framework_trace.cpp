// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.os.PerfettoTrace natives for the Windows engine. AndroDos has no
// Perfetto tracing service, so no category is ever enabled and no session can
// be started. Categories and event extras are still real allocations: the
// original NativeAllocationRegistry frees them through native_delete's
// function, exactly as on a device. With every category disabled the original
// Java builders take their no-op path and never emit.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <utility>

namespace {
struct TraceObject {uint32_t magic;bool registered;};
constexpr uint32_t kCategory=0x43415447;  // 'CATG'
constexpr uint32_t kExtra=0x45585452;     // 'EXTR'
jlong make(uint32_t magic) {
    auto* object=static_cast<TraceObject*>(std::calloc(1,sizeof(TraceObject)));
    if(!object)return 0;
    object->magic=magic;return static_cast<jlong>(reinterpret_cast<uintptr_t>(object));
}
TraceObject* as(jlong value,uint32_t magic) {
    auto* object=reinterpret_cast<TraceObject*>(static_cast<uintptr_t>(value));
    return object && object->magic==magic ? object : nullptr;
}
void release(void* value) {
    auto* object=static_cast<TraceObject*>(value);
    if(object){object->magic=0;std::free(object);}
}
void throw_unavailable(JNIEnv* env) {
    auto type=env->FindClass("java/lang/UnsupportedOperationException");
    if(type){env->ThrowNew(type,"Perfetto tracing sessions are not available on AndroDos");env->DeleteLocalRef(type);}
}

// PerfettoTrace
jlong trace_process_uuid(){return static_cast<jlong>(0x416e64726f446f73ull^GetCurrentProcessId());}
jlong trace_thread_uuid(jlong tid){return trace_process_uuid()^(static_cast<jlong>(tid)<<20);}
void trace_activate_trigger(JNIEnv*,jclass,jstring,jint){}
void trace_register(JNIEnv*,jclass,jboolean){}
jlong trace_start_session(JNIEnv* env,jclass,jboolean,jbyteArray){throw_unavailable(env);return 0;}
jbyteArray trace_stop_session(JNIEnv* env,jclass,jlong){throw_unavailable(env);return nullptr;}
// PerfettoTrace.Category
jlong category_init(JNIEnv* env,jclass,jstring,jstring,jstring) {
    const auto value=make(kCategory);
    if(!value){auto type=env->FindClass("java/lang/OutOfMemoryError");if(type)env->ThrowNew(type,"Perfetto category");}
    return value;
}
jlong category_delete(){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release));}
void category_register(jlong value){if(auto* c=as(value,kCategory))c->registered=true;}
void category_unregister(jlong value){if(auto* c=as(value,kCategory))c->registered=false;}
jboolean category_enabled(jlong){return JNI_FALSE;}
jlong category_extra(jlong){return 0;}
// PerfettoTrackEventExtra
jlong extra_init(){return make(kExtra);}
jlong extra_delete(){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release));}
void extra_add_arg(jlong,jlong){}
void extra_clear_args(jlong){}
void extra_emit(JNIEnv*,jclass,jint,jlong,jstring,jlong){}

JNINativeMethod trace_methods[]={
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_process_track_uuid","()J",trace_process_uuid),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_thread_track_uuid","(J)J",trace_thread_uuid),
    MAKE_JNI_FAST_NATIVE_METHOD("native_activate_trigger","(Ljava/lang/String;I)V",trace_activate_trigger),
    MAKE_JNI_FAST_NATIVE_METHOD("native_register","(Z)V",trace_register),
    MAKE_JNI_NATIVE_METHOD("native_start_session","(Z[B)J",trace_start_session),
    MAKE_JNI_NATIVE_METHOD("native_stop_session","(J)[B",trace_stop_session)
};
JNINativeMethod category_methods[]={
    MAKE_JNI_FAST_NATIVE_METHOD("native_init","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)J",category_init),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_delete","()J",category_delete),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_register","(J)V",category_register),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_unregister","(J)V",category_unregister),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_is_enabled","(J)Z",category_enabled),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_get_extra_ptr","(J)J",category_extra)
};
JNINativeMethod extra_methods[]={
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_init","()J",extra_init),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_delete","()J",extra_delete),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_add_arg","(JJ)V",extra_add_arg),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("native_clear_args","(J)V",extra_clear_args),
    MAKE_JNI_FAST_NATIVE_METHOD("native_emit","(IJLjava/lang/String;J)V",extra_emit)
};
// android.os.Trace (atrace). nativeIsTagEnabled is registered with the
// resource JNI and reports every tag disabled, so the Java Trace methods never
// reach begin/end/counter natives; they are registered as no-ops all the same.
// Whether an app may be traced is accepted and has no effect.
void atrace_allowed(JNIEnv*,jclass,jboolean){}
void atrace_enabled(JNIEnv*,jclass,jboolean){}
void atrace_counter(JNIEnv*,jclass,jlong,jstring,jlong){}
void atrace_begin(JNIEnv*,jclass,jlong,jstring){}
void atrace_end(JNIEnv*,jclass,jlong){}
void atrace_async(JNIEnv*,jclass,jlong,jstring,jint){}
void atrace_track(JNIEnv*,jclass,jlong,jstring,jstring,jint){}
void atrace_track_end(JNIEnv*,jclass,jlong,jstring,jint){}
void atrace_instant(JNIEnv*,jclass,jlong,jstring){}
void atrace_instant_track(JNIEnv*,jclass,jlong,jstring,jstring){}
JNINativeMethod atrace_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeSetAppTracingAllowed","(Z)V",atrace_allowed),
    MAKE_JNI_NATIVE_METHOD("nativeSetTracingEnabled","(Z)V",atrace_enabled),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeTraceCounter","(JLjava/lang/String;J)V",atrace_counter),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeTraceBegin","(JLjava/lang/String;)V",atrace_begin),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeTraceEnd","(J)V",atrace_end),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAsyncTraceBegin","(JLjava/lang/String;I)V",atrace_async),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAsyncTraceEnd","(JLjava/lang/String;I)V",atrace_async),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAsyncTraceForTrackBegin","(JLjava/lang/String;Ljava/lang/String;I)V",atrace_track),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAsyncTraceForTrackEnd","(JLjava/lang/String;I)V",atrace_track_end),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeInstant","(JLjava/lang/String;)V",atrace_instant),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeInstantForTrack","(JLjava/lang/String;Ljava/lang/String;)V",atrace_instant_track)
};
// android.graphics.HardwareRenderer process flag: HWUI debugging (debug
// properties, overdraw tools) is not available, so the request has no effect.
// The GPU renderer itself is A5 work.
void renderer_debugging(JNIEnv*,jclass,jboolean){}
// Process-wide renderer settings. They are kept here until a window renderer
// exists (A2 software frames, A5 HWUI on the GPU), which reads them; drawing is
// enabled unless the app disables it, as in HWUI's Properties.
std::atomic<jint> renderer_density{0};
std::atomic<bool> renderer_high_contrast{false};
std::atomic<bool> renderer_drawing{true};
struct DisplayFacts{jint width=0,height=0,format=0;jfloat refresh=0;jlong dataspace=0,vsync=0;
    jboolean wide=false,hdr=false,hlg=false;};
std::mutex renderer_lock;DisplayFacts renderer_display;
void renderer_density_dpi(JNIEnv*,jclass,jint dpi){renderer_density=dpi;}
void renderer_contrast(JNIEnv*,jclass,jboolean value){renderer_high_contrast=value!=JNI_FALSE;}
void renderer_display_info(JNIEnv*,jclass,jint width,jint height,jfloat refresh,jint format,jlong dataspace,
        jlong vsync,jboolean wide,jboolean hdr,jboolean hlg) {
    std::lock_guard<std::mutex> guard(renderer_lock);
    renderer_display={width,height,format,refresh,dataspace,vsync,wide,hdr,hlg};
}
void renderer_set_drawing(JNIEnv*,jclass,jboolean value){renderer_drawing=value!=JNI_FALSE;}
// Process facts HWUI reads when a renderer starts (A5 for GPU rendering).
std::atomic<bool> renderer_rt_animations{true},renderer_high_end{false},renderer_low_ram{false},
    renderer_system{false},renderer_isolated{false};
std::atomic<jint> renderer_priority{0};
void renderer_rt_anim(JNIEnv*,jclass,jboolean value){renderer_rt_animations=value!=JNI_FALSE;}
void renderer_high_end_gfx(JNIEnv*,jclass,jboolean value){renderer_high_end=value!=JNI_FALSE;}
void renderer_low_ram_flag(JNIEnv*,jclass,jboolean value){renderer_low_ram=value!=JNI_FALSE;}
void renderer_system_flag(JNIEnv*,jclass,jboolean value){renderer_system=value!=JNI_FALSE;}
void renderer_isolated_flag(JNIEnv*,jclass,jboolean value){renderer_isolated=value!=JNI_FALSE;}
void renderer_context_priority(JNIEnv*,jclass,jint value){renderer_priority=value;}
// No GPU memory or caches exist before A5; there is nothing to trim.
void renderer_trim(JNIEnv*,jclass,jint){}
// HWUI debug property overrides (developer options) have no renderer to apply to.
void renderer_override_property(JNIEnv*,jclass,jstring,jstring){}
jboolean renderer_webview_overlays(JNIEnv*,jclass){return JNI_FALSE;}
// ViewRootImpl warms the device's graphics-buffer allocator (gralloc) early.
// Software windows (A2) allocate their buffers on demand; there is no
// allocator service to warm.
void renderer_pre_init_allocator(JNIEnv*,jclass){}
jboolean renderer_is_drawing(JNIEnv*,jclass){return renderer_drawing?JNI_TRUE:JNI_FALSE;}
// ActivityThread names the app's shader caches (its device-protected cache
// directory) once it knows the app's packages. There is no GPU pipeline
// before A5, so nothing is compiled or stored; the paths are kept for it.
std::string renderer_shader_cache,renderer_skia_cache;
void renderer_setup_shader_cache(JNIEnv* env,jclass,jstring cache,jstring skia) {
    auto text=[env](jstring value){
        std::string result;if(!value)return result;
        const char* chars=env->GetStringUTFChars(value,nullptr);if(!chars)return result;
        result=chars;env->ReleaseStringUTFChars(value,chars);return result;
    };
    std::string first=text(cache),second=text(skia);
    std::lock_guard<std::mutex> guard(renderer_lock);
    renderer_shader_cache=std::move(first);renderer_skia_cache=std::move(second);
}
JNINativeMethod renderer_methods[]={
    MAKE_JNI_NATIVE_METHOD("nSetDebuggingEnabled","(Z)V",renderer_debugging),
    MAKE_JNI_NATIVE_METHOD("nSetDisplayDensityDpi","(I)V",renderer_density_dpi),
    MAKE_JNI_NATIVE_METHOD("nSetHighContrastText","(Z)V",renderer_contrast),
    MAKE_JNI_NATIVE_METHOD("nInitDisplayInfo","(IIFIJJZZZ)V",renderer_display_info),
    MAKE_JNI_NATIVE_METHOD("nSetDrawingEnabled","(Z)V",renderer_set_drawing),
    MAKE_JNI_NATIVE_METHOD("nIsDrawingEnabled","()Z",renderer_is_drawing),
    MAKE_JNI_NATIVE_METHOD("nSetRtAnimationsEnabled","(Z)V",renderer_rt_anim),
    MAKE_JNI_NATIVE_METHOD("nSetIsHighEndGfx","(Z)V",renderer_high_end_gfx),
    MAKE_JNI_NATIVE_METHOD("nSetIsLowRam","(Z)V",renderer_low_ram_flag),
    MAKE_JNI_NATIVE_METHOD("nSetIsSystemOrPersistent","(Z)V",renderer_system_flag),
    MAKE_JNI_NATIVE_METHOD("nSetIsolatedProcess","(Z)V",renderer_isolated_flag),
    MAKE_JNI_NATIVE_METHOD("nSetContextPriority","(I)V",renderer_context_priority),
    MAKE_JNI_NATIVE_METHOD("nTrimMemory","(I)V",renderer_trim),
    MAKE_JNI_NATIVE_METHOD("nTrimCaches","(I)V",renderer_trim),
    MAKE_JNI_NATIVE_METHOD("nOverrideProperty","(Ljava/lang/String;Ljava/lang/String;)V",renderer_override_property),
    MAKE_JNI_NATIVE_METHOD("isWebViewOverlaysEnabled","()Z",renderer_webview_overlays),
    MAKE_JNI_NATIVE_METHOD("preInitBufferAllocator","()V",renderer_pre_init_allocator),
    MAKE_JNI_NATIVE_METHOD("setupShadersDiskCache","(Ljava/lang/String;Ljava/lang/String;)V",renderer_setup_shader_cache)
};
// com.android.internal.os.DebugStore: an on-device ring of lifecycle events
// that ANR reports include. AndroDos has no ANR reporter yet; events are not
// stored, and begin returns a fresh nonzero ID so end calls pair correctly.
std::atomic<jlong> debug_event_id{0};
jlong debug_begin(JNIEnv*,jclass,jstring,jobject){return ++debug_event_id;}
void debug_end(JNIEnv*,jclass,jlong,jobject){}
void debug_record(JNIEnv*,jclass,jstring,jobject){}
JNINativeMethod debug_methods[]={
    MAKE_JNI_NATIVE_METHOD("beginEventNative","(Ljava/lang/String;Ljava/util/List;)J",debug_begin),
    MAKE_JNI_NATIVE_METHOD("endEventNative","(JLjava/util/List;)V",debug_end),
    MAKE_JNI_NATIVE_METHOD("recordEventNative","(Ljava/lang/String;Ljava/util/List;)V",debug_record)
};
// android.util.StatsLog: atoms for statsd. There is no statsd on AndroDos;
// encoded atoms are accepted and dropped. The library it loads
// (libstats_jni.so) is bound to the engine by the Windows loader.
void stats_write(JNIEnv*,jclass,jbyteArray,jint,jint){}
JNINativeMethod stats_methods[]={
    MAKE_JNI_NATIVE_METHOD("writeImpl","([BII)V",stats_write)
};
// android.os.GraphicsEnvironment: on a device these configure the GLES/Vulkan
// loader (debug layers, updatable or ANGLE drivers, GPU statistics). AndroDos
// has no GPU driver loader yet (A5 plans ANGLE on Direct3D 11); the
// configuration is accepted and has no effect. The process is not debuggable,
// so no layer injection is offered.
jboolean gfx_debuggable(JNIEnv*,jclass){return JNI_FALSE;}
void gfx_layer_paths(JNIEnv*,jclass,jobject,jstring){}
void gfx_debug_layers(JNIEnv*,jclass,jstring){}
void gfx_driver_path(JNIEnv*,jclass,jstring,jstring){}
void gfx_gpu_stats(JNIEnv*,jclass,jstring,jstring,jlong,jlong,jstring,jint){}
void gfx_angle_info(JNIEnv*,jclass,jstring,jboolean,jstring,jobjectArray){}
jboolean gfx_inject_layers(JNIEnv*,jclass){return JNI_FALSE;}
void gfx_toggle_angle(JNIEnv*,jclass,jboolean){}
void gfx_hint_launch(JNIEnv*,jclass){}
JNINativeMethod graphics_environment_methods[]={
    MAKE_JNI_NATIVE_METHOD("isDebuggable","()Z",gfx_debuggable),
    MAKE_JNI_NATIVE_METHOD("setLayerPaths","(Ljava/lang/ClassLoader;Ljava/lang/String;)V",gfx_layer_paths),
    MAKE_JNI_NATIVE_METHOD("setDebugLayers","(Ljava/lang/String;)V",gfx_debug_layers),
    MAKE_JNI_NATIVE_METHOD("setDebugLayersGLES","(Ljava/lang/String;)V",gfx_debug_layers),
    MAKE_JNI_NATIVE_METHOD("setDriverPathAndSphalLibraries","(Ljava/lang/String;Ljava/lang/String;)V",gfx_driver_path),
    MAKE_JNI_NATIVE_METHOD("setGpuStats","(Ljava/lang/String;Ljava/lang/String;JJLjava/lang/String;I)V",gfx_gpu_stats),
    MAKE_JNI_NATIVE_METHOD("nativeSetAngleInfo","(Ljava/lang/String;ZLjava/lang/String;[Ljava/lang/String;)V",gfx_angle_info),
    MAKE_JNI_NATIVE_METHOD("setInjectLayersPrSetDumpable","()Z",gfx_inject_layers),
    MAKE_JNI_NATIVE_METHOD("nativeToggleAngleAsSystemDriver","(Z)V",gfx_toggle_angle),
    MAKE_JNI_NATIVE_METHOD("hintActivityLaunch","()V",gfx_hint_launch)
};
// android.net.TrafficStats socket tags attribute traffic to an app or tag in
// the kernel's eBPF accounting. Windows has no per-app traffic accounting, so
// tags are accepted and not recorded; they grant and limit nothing. Sockets
// themselves are A7 work. The library TrafficStats loads
// (libframework-connectivity-tiramisu-jni.so) is bound to the engine.
jint traffic_tag(JNIEnv*,jclass,jobject,jint,jint){return 0;}
jint traffic_untag(JNIEnv*,jclass,jobject){return 0;}
JNINativeMethod traffic_methods[]={
    MAKE_JNI_NATIVE_METHOD("native_tagSocketFd","(Ljava/io/FileDescriptor;II)I",traffic_tag),
    MAKE_JNI_NATIVE_METHOD("native_untagSocketFd","(Ljava/io/FileDescriptor;)I",traffic_untag)
};
// android.app.ActivityThread: heapprofd initialization for profileable apps
// (no heap profiler on Windows yet) and the purge of pending native graphics
// resources on low memory (no pending GPU resources before A5).
void thread_heap_profiling(JNIEnv*,jobject){}
void thread_purge_resources(JNIEnv*,jobject){}
JNINativeMethod activity_thread_methods[]={
    MAKE_JNI_NATIVE_METHOD("nInitZygoteChildHeapProfiling","()V",thread_heap_profiling),
    MAKE_JNI_NATIVE_METHOD("nPurgePendingResources","()V",thread_purge_resources)
};
// android.tracing.perfetto (ProtoLog and other SDK data sources). Without a
// Perfetto service no tracing session ever starts: data sources are real
// registrations freed by the original finalizer, instance iteration is always
// empty, so the original Java code never writes packets. A tracing context
// exists only inside such an iteration; reaching one outside it is an error.
constexpr uint32_t kDataSource=0x44535243;  // 'DSRC'
void producer_init(JNIEnv*,jclass,jint,jint){}
jlong source_create(JNIEnv* env,jclass,jobject,jstring) {
    const auto value=make(kDataSource);
    if(!value){auto type=env->FindClass("java/lang/OutOfMemoryError");if(type)env->ThrowNew(type,"Perfetto data source");}
    return value;
}
jlong source_finalizer(JNIEnv*,jclass){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release));}
void source_register(JNIEnv*,jclass,jlong value,jint,jboolean,jboolean){if(auto* s=as(value,kDataSource))s->registered=true;}
void source_flush(JNIEnv*,jclass,jlong){}
jobject source_instance(JNIEnv*,jclass,jlong,jint){return nullptr;}
void source_release_instance(JNIEnv*,jclass,jlong,jint){}
jboolean source_iterate_begin(JNIEnv*,jclass,jlong){return JNI_FALSE;}
jboolean source_iterate_next(JNIEnv*,jclass,jlong){return JNI_FALSE;}
void source_iterate_break(JNIEnv*,jclass,jlong){}
jint source_instance_index(JNIEnv* env,jclass,jlong) {
    auto type=env->FindClass("java/lang/IllegalStateException");
    if(type)env->ThrowNew(type,"No active Perfetto tracing instance on AndroDos");
    return -1;
}
void source_write(JNIEnv*,jclass,jlong,jobjectArray){}
void context_unavailable(JNIEnv* env) {
    auto type=env->FindClass("java/lang/IllegalStateException");
    if(type)env->ThrowNew(type,"No Perfetto tracing context on AndroDos");
}
jobject context_get(JNIEnv* env,jclass,jlong){context_unavailable(env);return nullptr;}
void context_set(JNIEnv* env,jclass,jlong,jobject){context_unavailable(env);}
JNINativeMethod producer_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativePerfettoProducerInit","(II)V",producer_init)
};
JNINativeMethod data_source_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeRegisterDataSource","(JIZZ)V",source_register),
    MAKE_JNI_NATIVE_METHOD("nativeCreate","(Landroid/tracing/perfetto/DataSource;Ljava/lang/String;)J",source_create),
    MAKE_JNI_NATIVE_METHOD("nativeFlushAll","(J)V",source_flush),
    MAKE_JNI_NATIVE_METHOD("nativeGetFinalizer","()J",source_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeGetPerfettoInstanceLocked","(JI)Landroid/tracing/perfetto/DataSourceInstance;",source_instance),
    MAKE_JNI_NATIVE_METHOD("nativeReleasePerfettoInstanceLocked","(JI)V",source_release_instance),
    MAKE_JNI_NATIVE_METHOD("nativePerfettoDsTraceIterateBegin","(J)Z",source_iterate_begin),
    MAKE_JNI_NATIVE_METHOD("nativePerfettoDsTraceIterateNext","(J)Z",source_iterate_next),
    MAKE_JNI_NATIVE_METHOD("nativePerfettoDsTraceIterateBreak","(J)V",source_iterate_break),
    MAKE_JNI_NATIVE_METHOD("nativeGetPerfettoDsInstanceIndex","(J)I",source_instance_index),
    MAKE_JNI_NATIVE_METHOD("nativeWritePackets","(J[[B)V",source_write)
};
JNINativeMethod tracing_context_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeGetCustomTls","(J)Ljava/lang/Object;",context_get),
    MAKE_JNI_NATIVE_METHOD("nativeSetCustomTls","(JLjava/lang/Object;)V",context_set),
    MAKE_JNI_NATIVE_METHOD("nativeGetIncrementalState","(J)Ljava/lang/Object;",context_get),
    MAKE_JNI_NATIVE_METHOD("nativeSetIncrementalState","(JLjava/lang/Object;)V",context_set)
};
// android.hardware.SystemSensorManager (core/jni android_hardware_SensorManager.cpp
// over libsensor and the sensor service on a device): the host reports a device
// with no sensors (a PC exposes none to the app): no sensor at any index, no
// dynamic or runtime sensors, no data injection, and the channel and queue calls
// that need a sensor fail with EINVAL. getDefaultSensor is then null and
// registerListener false, as on a device without that sensor. HeliBoard and
// Open Camera stopped on nativeClassInit (matrix run 49181225572).
constexpr int kSensorEinval=-22;
char sensor_manager_token,sensor_queue_token;
void sensor_class_init(JNIEnv*,jclass){}
jlong sensor_create(JNIEnv*,jclass,jstring){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&sensor_manager_token));}
jboolean sensor_at_index(JNIEnv*,jclass,jlong,jobject,jint){return JNI_FALSE;}
void sensor_list(JNIEnv*,jclass,jlong,jobject){}
void sensor_runtime_list(JNIEnv*,jclass,jlong,jint,jobject){}
jboolean sensor_injection(JNIEnv*,jclass,jlong){return JNI_FALSE;}
jint sensor_create_channel(JNIEnv*,jclass,jlong,jint,jlong,jint,jint,jobject){return kSensorEinval;}
void sensor_destroy_channel(JNIEnv*,jclass,jlong,jint){}
jint sensor_config_channel(JNIEnv*,jclass,jlong,jint,jint,jint){return kSensorEinval;}
jint sensor_operation_parameter(JNIEnv*,jclass,jlong,jint,jint,jfloatArray,jintArray){return kSensorEinval;}
jlong sensor_queue_init(JNIEnv*,jclass,jlong,jobject,jobject,jstring,jint,jstring,jstring){return static_cast<jlong>(reinterpret_cast<uintptr_t>(&sensor_queue_token));}
jint sensor_enable(JNIEnv*,jclass,jlong,jint,jint,jint){return kSensorEinval;}
jint sensor_disable(JNIEnv*,jclass,jlong,jint){return 0;}
void sensor_queue_destroy(JNIEnv*,jclass,jlong){}
jint sensor_flush(JNIEnv*,jclass,jlong){return kSensorEinval;}
jint sensor_inject(JNIEnv*,jclass,jlong,jint,jfloatArray,jint,jlong){return kSensorEinval;}
JNINativeMethod sensor_manager_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeClassInit","()V",sensor_class_init),
    MAKE_JNI_NATIVE_METHOD("nativeCreate","(Ljava/lang/String;)J",sensor_create),
    MAKE_JNI_NATIVE_METHOD("nativeGetSensorAtIndex","(JLandroid/hardware/Sensor;I)Z",sensor_at_index),
    MAKE_JNI_NATIVE_METHOD("nativeGetDefaultDeviceSensorAtIndex","(JLandroid/hardware/Sensor;I)Z",sensor_at_index),
    MAKE_JNI_NATIVE_METHOD("nativeGetDynamicSensors","(JLjava/util/List;)V",sensor_list),
    MAKE_JNI_NATIVE_METHOD("nativeGetRuntimeSensors","(JILjava/util/List;)V",sensor_runtime_list),
    MAKE_JNI_NATIVE_METHOD("nativeIsDataInjectionEnabled","(J)Z",sensor_injection),
    MAKE_JNI_NATIVE_METHOD("nativeIsReplayDataInjectionEnabled","(J)Z",sensor_injection),
    MAKE_JNI_NATIVE_METHOD("nativeIsHalBypassReplayDataInjectionEnabled","(J)Z",sensor_injection),
    MAKE_JNI_NATIVE_METHOD("nativeCreateDirectChannel","(JIJIILandroid/hardware/HardwareBuffer;)I",sensor_create_channel),
    MAKE_JNI_NATIVE_METHOD("nativeDestroyDirectChannel","(JI)V",sensor_destroy_channel),
    MAKE_JNI_NATIVE_METHOD("nativeConfigDirectChannel","(JIII)I",sensor_config_channel),
    MAKE_JNI_NATIVE_METHOD("nativeSetOperationParameter","(JII[F[I)I",sensor_operation_parameter)
};
JNINativeMethod sensor_queue_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInitBaseEventQueue","(JLjava/lang/ref/WeakReference;Landroid/os/MessageQueue;Ljava/lang/String;ILjava/lang/String;Ljava/lang/String;)J",sensor_queue_init),
    MAKE_JNI_NATIVE_METHOD("nativeEnableSensor","(JIII)I",sensor_enable),
    MAKE_JNI_NATIVE_METHOD("nativeDisableSensor","(JI)I",sensor_disable),
    MAKE_JNI_NATIVE_METHOD("nativeDestroySensorEventQueue","(J)V",sensor_queue_destroy),
    MAKE_JNI_NATIVE_METHOD("nativeFlushSensor","(J)I",sensor_flush),
    MAKE_JNI_NATIVE_METHOD("nativeInjectSensorData","(JI[FIJ)I",sensor_inject)
};
// android.os.SELinux (core/jni android_os_SELinux.cpp): Windows has no
// SELinux, so the answers are the original's when SELinux is disabled: not
// enabled or enforced, no contexts (null), labels cannot be set, access
// checks and restorecon succeed. Termux asked for its context at start (run
// 49236705704).
jboolean selinux_false(JNIEnv*,jclass){return JNI_FALSE;}
jstring selinux_lookup(JNIEnv*,jclass,jstring){return nullptr;}
jboolean selinux_set_create(JNIEnv*,jclass,jstring){return JNI_FALSE;}
jboolean selinux_set_file(JNIEnv*,jclass,jstring,jstring){return JNI_FALSE;}
jstring selinux_file_context(JNIEnv*,jclass,jstring){return nullptr;}
jstring selinux_fd_context(JNIEnv*,jclass,jobject){return nullptr;}
jstring selinux_context(JNIEnv*,jclass){return nullptr;}
jstring selinux_pid_context(JNIEnv*,jclass,jint){return nullptr;}
jboolean selinux_access(JNIEnv*,jclass,jstring,jstring,jstring,jstring){return JNI_TRUE;}
jboolean selinux_restorecon(JNIEnv*,jclass,jstring,jint){return JNI_TRUE;}
jint selinux_genfs_version(JNIEnv*,jclass){return 0;}
JNINativeMethod selinux_methods[]={
    MAKE_JNI_NATIVE_METHOD("fileSelabelLookup","(Ljava/lang/String;)Ljava/lang/String;",selinux_lookup),
    MAKE_JNI_NATIVE_METHOD("isSELinuxEnabled","()Z",selinux_false),
    MAKE_JNI_NATIVE_METHOD("isSELinuxEnforced","()Z",selinux_false),
    MAKE_JNI_NATIVE_METHOD("setFSCreateContext","(Ljava/lang/String;)Z",selinux_set_create),
    MAKE_JNI_NATIVE_METHOD("setFileContext","(Ljava/lang/String;Ljava/lang/String;)Z",selinux_set_file),
    MAKE_JNI_NATIVE_METHOD("getFileContext","(Ljava/lang/String;)Ljava/lang/String;",selinux_file_context),
    MAKE_JNI_NATIVE_METHOD("getPeerContext","(Ljava/io/FileDescriptor;)Ljava/lang/String;",selinux_fd_context),
    MAKE_JNI_NATIVE_METHOD("getFileContext","(Ljava/io/FileDescriptor;)Ljava/lang/String;",selinux_fd_context),
    MAKE_JNI_NATIVE_METHOD("getContext","()Ljava/lang/String;",selinux_context),
    MAKE_JNI_NATIVE_METHOD("getPidContext","(I)Ljava/lang/String;",selinux_pid_context),
    MAKE_JNI_NATIVE_METHOD("checkSELinuxAccess","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z",selinux_access),
    MAKE_JNI_NATIVE_METHOD("native_restorecon","(Ljava/lang/String;I)Z",selinux_restorecon),
    MAKE_JNI_NATIVE_METHOD("getGenfsLabelsVersion","()I",selinux_genfs_version)
};
template<size_t N>bool bind(JNIEnv* env,const char* name,JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}

// Registered before any class initializer runs: PerfettoTrace's static
// initializer creates and registers its message-queue category.
bool AndroDosRegisterFrameworkTrace(JNIEnv* env) {
    return bind(env,"android/os/PerfettoTrace",trace_methods) &&
           bind(env,"android/os/PerfettoTrace$Category",category_methods) &&
           bind(env,"android/os/PerfettoTrackEventExtra",extra_methods) &&
           bind(env,"android/os/Trace",atrace_methods) &&
           bind(env,"android/graphics/HardwareRenderer",renderer_methods) &&
           bind(env,"com/android/internal/os/DebugStore",debug_methods) &&
           bind(env,"android/util/StatsLog",stats_methods) &&
           bind(env,"android/os/GraphicsEnvironment",graphics_environment_methods) &&
           bind(env,"android/net/TrafficStats",traffic_methods) &&
           bind(env,"android/app/ActivityThread",activity_thread_methods) &&
           bind(env,"android/tracing/perfetto/Producer",producer_methods) &&
           bind(env,"android/tracing/perfetto/DataSource",data_source_methods) &&
           bind(env,"android/tracing/perfetto/TracingContext",tracing_context_methods) &&
           bind(env,"android/hardware/SystemSensorManager",sensor_manager_methods) &&
           bind(env,"android/hardware/SystemSensorManager$BaseEventQueue",sensor_queue_methods) &&
           bind(env,"android/os/SELinux",selinux_methods);
}
