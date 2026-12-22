// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.AttributionSourceState;
import android.graphics.Rect;
import android.hardware.CameraExtensionSessionStats;
import android.hardware.CameraInfo;
import android.hardware.CameraStatus;
import android.hardware.ICamera;
import android.hardware.ICameraClient;
import android.hardware.ICameraService;
import android.hardware.ICameraServiceListener;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraMetadata;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.CaptureResult;
import android.hardware.camera2.ICameraDeviceCallbacks;
import android.hardware.camera2.ICameraDeviceUser;
import android.hardware.camera2.ICameraInjectionCallback;
import android.hardware.camera2.ICameraInjectionSession;
import android.hardware.camera2.impl.CameraMetadataNative;
import android.hardware.camera2.params.SessionConfiguration;
import android.hardware.camera2.params.StreamConfiguration;
import android.hardware.camera2.params.StreamConfigurationDuration;
import android.hardware.camera2.params.VendorTagDescriptor;
import android.hardware.camera2.params.VendorTagDescriptorCache;
import android.hardware.camera2.utils.CameraIdAndSessionConfiguration;
import android.hardware.camera2.utils.ConcurrentCameraIdCombination;
import android.os.IBinder;
import android.os.RemoteException;
import android.os.ServiceSpecificException;
import android.util.Range;
import android.util.Rational;
import android.util.Size;
import android.util.SizeF;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;

/**
 * The camera service (media.camera) that CameraManager asks: the PC's webcam as
 * a back and a front camera, or no camera (CAMERA-HOST.md). What the camera says of itself is
 * what a webcam behind Media Foundation can do here: LIMITED, automatic
 * exposure and white balance, fixed focus, no flash, no zoom, no RAW. The
 * lens's numbers are a usual webcam's: Windows does not tell them.
 */
final class HostCameraService extends ICameraService.Stub {
    static final String SERVICE = "media.camera";
    // HAL formats of the streams (system/graphics.h).
    static final int BLOB = 0x21;
    static final int PRIVATE = 0x22;
    static final int YUV = 0x23;
    static final long FRAME_NS = 33_333_333L;
    private static final int WIDTH = 1920;
    private static final int HEIGHT = 1080;
    private static final Rect ARRAY = new Rect(0, 0, WIDTH, HEIGHT);

    private final List<ICameraServiceListener> listeners = new ArrayList<>();
    private int open = -1;  // the opened camera's id
    /** Listeners are called away from the service's callers, which hold their own locks. */
    private final ExecutorService teller = Executors.newSingleThreadExecutor(new ThreadFactory() {
        @Override public Thread newThread(Runnable work) {
            Thread thread = new Thread(work, "AndroDos camera status");
            thread.setDaemon(true);
            return thread;
        }
    });

    static ServiceSpecificException failure(int code, String message) {
        return new ServiceSpecificException(code, message);
    }

    private static int known(String id) {
        for (int i = 0; i < HostCamera.number(); i++) {
            if (Integer.toString(i).equals(id)) {
                return i;
            }
        }
        throw failure(ERROR_ILLEGAL_ARGUMENT, "Unknown camera ID " + id);
    }

    // ---- The list.

    @Override
    public CameraStatus[] addListener(ICameraServiceListener listener) {
        CameraStatus[] all = new CameraStatus[HostCamera.number()];
        synchronized (this) {
            listeners.add(listener);
            for (int id = 0; id < all.length; id++) {
                all[id] = new CameraStatus();
                all[id].cameraId = Integer.toString(id);
                all[id].status = open == id ? ICameraServiceListener.STATUS_NOT_AVAILABLE : ICameraServiceListener.STATUS_PRESENT;
                all[id].unavailablePhysicalCameras = new String[0];
                all[id].clientPackage = "";
            }
        }
        return all;
    }

    @Override
    public synchronized void removeListener(ICameraServiceListener listener) {
        listeners.remove(listener);
    }

    /** That camera was opened or closed. Of the other one nothing is told, as Android's service does. */
    void setOpen(final int id, boolean now) {
        final List<ICameraServiceListener> told;
        synchronized (this) {
            open = now ? id : -1;
            told = new ArrayList<>(listeners);
        }
        final int status = now ? ICameraServiceListener.STATUS_NOT_AVAILABLE : ICameraServiceListener.STATUS_PRESENT;
        teller.execute(new Runnable() {
            @Override public void run() {
                for (ICameraServiceListener listener : told) {
                    try {
                        listener.onStatusChanged(status, Integer.toString(id), 0);
                    } catch (RemoteException | RuntimeException e) {
                        HostLog.record("camera2.listener " + e);
                    }
                }
            }
        });
    }

    @Override
    public int getNumberOfCameras(int type, AttributionSourceState client, int devicePolicy) {
        return HostCamera.number();
    }

    @Override
    public CameraInfo getCameraInfo(int id, int rotationOverride, AttributionSourceState client, int devicePolicy) {
        known(Integer.toString(id));
        CameraInfo info = new CameraInfo();
        info.info.facing = id == HostCamera.FRONT ? android.hardware.Camera.CameraInfo.CAMERA_FACING_FRONT
                : android.hardware.Camera.CameraInfo.CAMERA_FACING_BACK;
        return info;
    }

    @Override
    public ICameraDeviceUser connectDevice(ICameraDeviceCallbacks callbacks, String id, int oomScoreOffset, int targetSdkVersion, int rotationOverride,
            AttributionSourceState client, int devicePolicy, boolean shared) {
        int number = known(id);
        if (!HostCamera.allowed()) {
            HostLog.record("camera2.open denied");
            throw failure(ERROR_PERMISSION_DENIED, "The user did not allow this app the camera");
        }
        HostCameraUser user = new HostCameraUser(this, number, callbacks);
        int result = user.open();
        if (result != HostCamera.OPENED) {
            HostLog.record("camera2.open " + id + " -> " + result);
            throw result == HostCamera.OTHER ? failure(ERROR_MAX_CAMERAS_IN_USE, "The other camera is open")
                    : failure(ERROR_CAMERA_IN_USE, "The camera is already open");
        }
        HostLog.record("camera2.open " + id);
        setOpen(number, true);
        return user;
    }

    // ---- What the camera is.

    private static StreamConfiguration[] configurations() {
        List<StreamConfiguration> list = new ArrayList<>();
        for (int format : new int[] {PRIVATE, YUV, BLOB}) {
            for (int[] size : HostCamera.SIZES) {
                list.add(new StreamConfiguration(format, size[0], size[1], false));
            }
        }
        return list.toArray(new StreamConfiguration[0]);
    }

    private static StreamConfigurationDuration[] durations(boolean stall) {
        List<StreamConfigurationDuration> list = new ArrayList<>();
        for (int format : new int[] {PRIVATE, YUV, BLOB}) {
            for (int[] size : HostCamera.SIZES) {
                list.add(new StreamConfigurationDuration(format, size[0], size[1], !stall ? FRAME_NS : format == BLOB ? 100_000_000L : 0));
            }
        }
        return list.toArray(new StreamConfigurationDuration[0]);
    }

    @SuppressWarnings("unchecked")
    private static Range<Integer>[] rates() {
        return new Range[] {new Range<>(15, 15), new Range<>(15, 30), new Range<>(30, 30)};
    }

    static CameraMetadataNative characteristics(int id) {
        CameraMetadataNative c = new CameraMetadataNative();
        c.set(CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL, CameraMetadata.INFO_SUPPORTED_HARDWARE_LEVEL_LIMITED);
        c.set(CameraCharacteristics.LENS_FACING, id == HostCamera.FRONT ? CameraMetadata.LENS_FACING_FRONT : CameraMetadata.LENS_FACING_BACK);
        c.set(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES, new int[] {CameraMetadata.REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE});
        c.set(CameraCharacteristics.REQUEST_MAX_NUM_OUTPUT_STREAMS, new int[] {0, 3, 1});
        c.set(CameraCharacteristics.REQUEST_MAX_NUM_INPUT_STREAMS, 0);
        c.set(CameraCharacteristics.REQUEST_PARTIAL_RESULT_COUNT, 1);
        c.set(CameraCharacteristics.REQUEST_PIPELINE_MAX_DEPTH, (byte) 4);
        c.set(CameraCharacteristics.SYNC_MAX_LATENCY, CameraMetadata.SYNC_MAX_LATENCY_UNKNOWN);

        c.set(CameraCharacteristics.SCALER_AVAILABLE_STREAM_CONFIGURATIONS, configurations());
        c.set(CameraCharacteristics.SCALER_AVAILABLE_MIN_FRAME_DURATIONS, durations(false));
        c.set(CameraCharacteristics.SCALER_AVAILABLE_STALL_DURATIONS, durations(true));
        c.set(CameraCharacteristics.SCALER_AVAILABLE_MAX_DIGITAL_ZOOM, 1f);
        c.set(CameraCharacteristics.SCALER_CROPPING_TYPE, CameraMetadata.SCALER_CROPPING_TYPE_CENTER_ONLY);

        c.set(CameraCharacteristics.SENSOR_ORIENTATION, 0);
        c.set(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE, ARRAY);
        c.set(CameraCharacteristics.SENSOR_INFO_PRE_CORRECTION_ACTIVE_ARRAY_SIZE, ARRAY);
        c.set(CameraCharacteristics.SENSOR_INFO_PIXEL_ARRAY_SIZE, new Size(WIDTH, HEIGHT));
        c.set(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE, new SizeF(4.8f, 2.7f));
        c.set(CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE, CameraMetadata.SENSOR_INFO_TIMESTAMP_SOURCE_UNKNOWN);
        c.set(CameraCharacteristics.SENSOR_AVAILABLE_TEST_PATTERN_MODES, new int[] {CameraMetadata.SENSOR_TEST_PATTERN_MODE_OFF});

        c.set(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS, new float[] {3.6f});
        c.set(CameraCharacteristics.LENS_INFO_AVAILABLE_APERTURES, new float[] {2f});
        c.set(CameraCharacteristics.LENS_INFO_AVAILABLE_FILTER_DENSITIES, new float[] {0f});
        c.set(CameraCharacteristics.LENS_INFO_AVAILABLE_OPTICAL_STABILIZATION, new int[] {CameraMetadata.LENS_OPTICAL_STABILIZATION_MODE_OFF});
        c.set(CameraCharacteristics.LENS_INFO_MINIMUM_FOCUS_DISTANCE, 0f);
        c.set(CameraCharacteristics.LENS_INFO_FOCUS_DISTANCE_CALIBRATION, CameraMetadata.LENS_INFO_FOCUS_DISTANCE_CALIBRATION_UNCALIBRATED);
        c.set(CameraCharacteristics.FLASH_INFO_AVAILABLE, false);

        c.set(CameraCharacteristics.CONTROL_AVAILABLE_MODES, new int[] {CameraMetadata.CONTROL_MODE_AUTO});
        c.set(CameraCharacteristics.CONTROL_AE_AVAILABLE_MODES, new int[] {CameraMetadata.CONTROL_AE_MODE_ON});
        c.set(CameraCharacteristics.CONTROL_AE_AVAILABLE_ANTIBANDING_MODES, new int[] {CameraMetadata.CONTROL_AE_ANTIBANDING_MODE_AUTO});
        c.set(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES, rates());
        c.set(CameraCharacteristics.CONTROL_AE_COMPENSATION_RANGE, new Range<>(0, 0));
        c.set(CameraCharacteristics.CONTROL_AE_COMPENSATION_STEP, new Rational(0, 1));
        c.set(CameraCharacteristics.CONTROL_AE_LOCK_AVAILABLE, false);
        c.set(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES, new int[] {CameraMetadata.CONTROL_AF_MODE_OFF});
        c.set(CameraCharacteristics.CONTROL_AWB_AVAILABLE_MODES, new int[] {CameraMetadata.CONTROL_AWB_MODE_AUTO});
        c.set(CameraCharacteristics.CONTROL_AWB_LOCK_AVAILABLE, false);
        c.set(CameraCharacteristics.CONTROL_AVAILABLE_EFFECTS, new int[] {CameraMetadata.CONTROL_EFFECT_MODE_OFF});
        c.set(CameraCharacteristics.CONTROL_AVAILABLE_SCENE_MODES, new int[] {CameraMetadata.CONTROL_SCENE_MODE_DISABLED});
        c.set(CameraCharacteristics.CONTROL_AVAILABLE_VIDEO_STABILIZATION_MODES, new int[] {CameraMetadata.CONTROL_VIDEO_STABILIZATION_MODE_OFF});
        c.set(CameraCharacteristics.CONTROL_MAX_REGIONS, new int[] {0, 0, 0});
        c.set(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE, new Range<>(1f, 1f));

        c.set(CameraCharacteristics.COLOR_CORRECTION_AVAILABLE_ABERRATION_MODES, new int[] {CameraMetadata.COLOR_CORRECTION_ABERRATION_MODE_OFF});
        c.set(CameraCharacteristics.EDGE_AVAILABLE_EDGE_MODES, new int[] {CameraMetadata.EDGE_MODE_OFF});
        c.set(CameraCharacteristics.HOT_PIXEL_AVAILABLE_HOT_PIXEL_MODES, new int[] {CameraMetadata.HOT_PIXEL_MODE_OFF});
        c.set(CameraCharacteristics.NOISE_REDUCTION_AVAILABLE_NOISE_REDUCTION_MODES, new int[] {CameraMetadata.NOISE_REDUCTION_MODE_OFF});
        c.set(CameraCharacteristics.SHADING_AVAILABLE_MODES, new int[] {CameraMetadata.SHADING_MODE_OFF});
        c.set(CameraCharacteristics.STATISTICS_INFO_AVAILABLE_FACE_DETECT_MODES, new int[] {CameraMetadata.STATISTICS_FACE_DETECT_MODE_OFF});
        c.set(CameraCharacteristics.STATISTICS_INFO_MAX_FACE_COUNT, 0);
        c.set(CameraCharacteristics.STATISTICS_INFO_AVAILABLE_HOT_PIXEL_MAP_MODES, new boolean[] {false});
        c.set(CameraCharacteristics.STATISTICS_INFO_AVAILABLE_LENS_SHADING_MAP_MODES, new int[] {CameraMetadata.STATISTICS_LENS_SHADING_MAP_MODE_OFF});
        c.set(CameraCharacteristics.TONEMAP_AVAILABLE_TONE_MAP_MODES, new int[] {CameraMetadata.TONEMAP_MODE_FAST});
        c.set(CameraCharacteristics.JPEG_AVAILABLE_THUMBNAIL_SIZES, new Size[] {new Size(0, 0)});

        int[] requests = tags(request(CameraMetadata.CONTROL_CAPTURE_INTENT_PREVIEW));
        c.set(CameraCharacteristics.REQUEST_AVAILABLE_REQUEST_KEYS, requests);
        c.set(CameraCharacteristics.REQUEST_AVAILABLE_RESULT_KEYS, tags(result(request(CameraMetadata.CONTROL_CAPTURE_INTENT_PREVIEW), 1)));
        c.set(CameraCharacteristics.REQUEST_AVAILABLE_CHARACTERISTICS_KEYS, new int[0]);  // so that it lists itself
        c.set(CameraCharacteristics.REQUEST_AVAILABLE_CHARACTERISTICS_KEYS, tags(c));
        return c;
    }

    /** The settings of a template (their number is the capture intent's). */
    static CameraMetadataNative request(int template) {
        CameraMetadataNative r = new CameraMetadataNative();
        r.set(CaptureRequest.CONTROL_CAPTURE_INTENT, template);
        r.set(CaptureRequest.CONTROL_MODE, CameraMetadata.CONTROL_MODE_AUTO);
        r.set(CaptureRequest.CONTROL_AE_MODE, CameraMetadata.CONTROL_AE_MODE_ON);
        r.set(CaptureRequest.CONTROL_AE_ANTIBANDING_MODE, CameraMetadata.CONTROL_AE_ANTIBANDING_MODE_AUTO);
        r.set(CaptureRequest.CONTROL_AE_EXPOSURE_COMPENSATION, 0);
        r.set(CaptureRequest.CONTROL_AE_LOCK, false);
        r.set(CaptureRequest.CONTROL_AE_PRECAPTURE_TRIGGER, CameraMetadata.CONTROL_AE_PRECAPTURE_TRIGGER_IDLE);
        r.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, new Range<>(15, 30));
        r.set(CaptureRequest.CONTROL_AF_MODE, CameraMetadata.CONTROL_AF_MODE_OFF);
        r.set(CaptureRequest.CONTROL_AF_TRIGGER, CameraMetadata.CONTROL_AF_TRIGGER_IDLE);
        r.set(CaptureRequest.CONTROL_AWB_MODE, CameraMetadata.CONTROL_AWB_MODE_AUTO);
        r.set(CaptureRequest.CONTROL_AWB_LOCK, false);
        r.set(CaptureRequest.CONTROL_EFFECT_MODE, CameraMetadata.CONTROL_EFFECT_MODE_OFF);
        r.set(CaptureRequest.CONTROL_SCENE_MODE, CameraMetadata.CONTROL_SCENE_MODE_DISABLED);
        r.set(CaptureRequest.CONTROL_VIDEO_STABILIZATION_MODE, CameraMetadata.CONTROL_VIDEO_STABILIZATION_MODE_OFF);
        r.set(CaptureRequest.CONTROL_ZOOM_RATIO, 1f);
        r.set(CaptureRequest.FLASH_MODE, CameraMetadata.FLASH_MODE_OFF);
        r.set(CaptureRequest.JPEG_ORIENTATION, 0);
        r.set(CaptureRequest.JPEG_QUALITY, (byte) 92);
        r.set(CaptureRequest.JPEG_THUMBNAIL_QUALITY, (byte) 90);
        r.set(CaptureRequest.JPEG_THUMBNAIL_SIZE, new Size(0, 0));
        r.set(CaptureRequest.LENS_APERTURE, 2f);
        r.set(CaptureRequest.LENS_FILTER_DENSITY, 0f);
        r.set(CaptureRequest.LENS_FOCAL_LENGTH, 3.6f);
        r.set(CaptureRequest.LENS_OPTICAL_STABILIZATION_MODE, CameraMetadata.LENS_OPTICAL_STABILIZATION_MODE_OFF);
        r.set(CaptureRequest.SCALER_CROP_REGION, ARRAY);
        r.set(CaptureRequest.STATISTICS_FACE_DETECT_MODE, CameraMetadata.STATISTICS_FACE_DETECT_MODE_OFF);
        r.set(CaptureRequest.STATISTICS_LENS_SHADING_MAP_MODE, CameraMetadata.STATISTICS_LENS_SHADING_MAP_MODE_OFF);
        r.set(CaptureRequest.TONEMAP_MODE, CameraMetadata.TONEMAP_MODE_FAST);
        return r;
    }

    /** What came of a request: its own settings, those the camera cannot do as they really were, and the state. */
    static CameraMetadataNative result(CameraMetadataNative settings, long time) {
        CameraMetadataNative r = new CameraMetadataNative(settings);
        r.set(CaptureResult.CONTROL_MODE, CameraMetadata.CONTROL_MODE_AUTO);
        r.set(CaptureResult.CONTROL_AE_MODE, CameraMetadata.CONTROL_AE_MODE_ON);
        r.set(CaptureResult.CONTROL_AE_STATE, CameraMetadata.CONTROL_AE_STATE_CONVERGED);
        r.set(CaptureResult.CONTROL_AF_MODE, CameraMetadata.CONTROL_AF_MODE_OFF);
        r.set(CaptureResult.CONTROL_AF_STATE, CameraMetadata.CONTROL_AF_STATE_INACTIVE);
        r.set(CaptureResult.CONTROL_AWB_MODE, CameraMetadata.CONTROL_AWB_MODE_AUTO);
        r.set(CaptureResult.CONTROL_AWB_STATE, CameraMetadata.CONTROL_AWB_STATE_CONVERGED);
        r.set(CaptureResult.CONTROL_ZOOM_RATIO, 1f);
        r.set(CaptureResult.FLASH_MODE, CameraMetadata.FLASH_MODE_OFF);
        r.set(CaptureResult.FLASH_STATE, CameraMetadata.FLASH_STATE_UNAVAILABLE);
        r.set(CaptureResult.LENS_STATE, CameraMetadata.LENS_STATE_STATIONARY);
        r.set(CaptureResult.REQUEST_PIPELINE_DEPTH, (byte) 1);
        r.set(CaptureResult.SCALER_CROP_REGION, ARRAY);
        r.set(CaptureResult.SENSOR_TIMESTAMP, time);
        r.set(CaptureResult.STATISTICS_SCENE_FLICKER, CameraMetadata.STATISTICS_SCENE_FLICKER_NONE);
        return r;
    }

    /** The tags a piece of metadata has, of those the framework's own keys name. */
    private static int[] tags(CameraMetadataNative metadata) {
        List<Integer> list = new ArrayList<>();
        for (Class<?> type : new Class<?>[] {CameraCharacteristics.class, CaptureRequest.class, CaptureResult.class}) {
            for (java.lang.reflect.Field field : type.getFields()) {
                String name;
                try {
                    Object key = java.lang.reflect.Modifier.isStatic(field.getModifiers()) ? field.get(null) : null;
                    name = key instanceof CameraCharacteristics.Key ? ((CameraCharacteristics.Key<?>) key).getName()
                            : key instanceof CaptureRequest.Key ? ((CaptureRequest.Key<?>) key).getName()
                            : key instanceof CaptureResult.Key ? ((CaptureResult.Key<?>) key).getName() : null;
                    if (name == null) {
                        continue;
                    }
                    int tag = CameraMetadataNative.getTag(name);
                    if (!list.contains(tag) && metadata.readValues(tag) != null) {
                        list.add(tag);
                    }
                } catch (IllegalAccessException | IllegalArgumentException e) {
                    continue;  // a key the framework makes itself, such as android.scaler.streamConfigurationMap
                }
            }
        }
        int[] out = new int[list.size()];
        for (int i = 0; i < out.length; i++) {
            out[i] = list.get(i);
        }
        return out;
    }

    @Override
    public CameraMetadataNative getCameraCharacteristics(String id, int targetSdkVersion, int rotationOverride, AttributionSourceState client,
            int devicePolicy) {
        return characteristics(known(id));
    }

    @Override
    public CameraMetadataNative getSessionCharacteristics(String id, int targetSdkVersion, int rotationOverride, SessionConfiguration session,
            AttributionSourceState client, int devicePolicy) {
        return characteristics(known(id));
    }

    static CameraMetadataNative template(int template) {
        if (template < ICameraDeviceUser.TEMPLATE_PREVIEW || template > ICameraDeviceUser.TEMPLATE_VIDEO_SNAPSHOT) {
            throw failure(ERROR_ILLEGAL_ARGUMENT, "Template " + template + " is not supported");
        }
        return request(template);
    }

    @Override
    public CameraMetadataNative createDefaultRequest(String id, int template, AttributionSourceState client, int devicePolicy) {
        known(id);
        return template(template);
    }

    @Override
    public boolean isSessionConfigurationWithParametersSupported(String id, int targetSdkVersion, SessionConfiguration session,
            AttributionSourceState client, int devicePolicy) {
        known(id);
        return HostCameraUser.supported(session);
    }

    // ---- What this camera has not.

    @Override
    public ICamera connect(ICameraClient client, int id, int targetSdkVersion, int rotationOverride, boolean forceSlowJpegMode,
            AttributionSourceState attribution, int devicePolicy) {
        throw failure(ERROR_INVALID_OPERATION, "android.hardware.Camera is served without the camera service");
    }

    @Override
    public ConcurrentCameraIdCombination[] getConcurrentCameraIds() {
        return new ConcurrentCameraIdCombination[0];
    }

    @Override
    public boolean isConcurrentSessionConfigurationSupported(CameraIdAndSessionConfiguration[] sessions, int targetSdkVersion,
            AttributionSourceState client, int devicePolicy) {
        return false;
    }

    @Override
    public void injectSessionParams(String id, CameraMetadataNative parameters) {
        throw failure(ERROR_INVALID_OPERATION, "injectSessionParams");
    }

    @Override
    public VendorTagDescriptor getCameraVendorTagDescriptor() {
        return null;
    }

    @Override
    public VendorTagDescriptorCache getCameraVendorTagCache() {
        return null;
    }

    @Override
    public String getLegacyParameters(int id) {
        throw failure(ERROR_INVALID_OPERATION, "getLegacyParameters");
    }

    @Override
    public boolean isHiddenPhysicalCamera(String id) {
        return false;
    }

    @Override
    public ICameraInjectionSession injectCamera(String packageName, String internalId, String externalId, ICameraInjectionCallback callback) {
        throw failure(ERROR_INVALID_OPERATION, "injectCamera");
    }

    @Override
    public void setTorchMode(String id, boolean enabled, IBinder binder, AttributionSourceState client, int devicePolicy) {
        throw failure(ERROR_ILLEGAL_ARGUMENT, "Camera " + id + " has no flash");
    }

    @Override
    public void turnOnTorchWithStrengthLevel(String id, int strength, IBinder binder, AttributionSourceState client, int devicePolicy) {
        throw failure(ERROR_ILLEGAL_ARGUMENT, "Camera " + id + " has no flash");
    }

    @Override
    public int getTorchStrengthLevel(String id, AttributionSourceState client, int devicePolicy) {
        throw failure(ERROR_ILLEGAL_ARGUMENT, "Camera " + id + " has no flash");
    }

    @Override public void notifySystemEvent(int event, int[] arguments) {}

    @Override public void notifyDisplayConfigurationChange() {}

    @Override public void notifyDeviceStateChange(long state) {}

    @Override
    public String reportExtensionSessionStats(CameraExtensionSessionStats stats) {
        return "";
    }
}
