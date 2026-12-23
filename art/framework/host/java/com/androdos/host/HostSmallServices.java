// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IGrammaticalInflectionManager;
import android.content.AttributionSource;
import android.content.pm.ICrossProfileApps;
import android.hardware.ISensorPrivacyManager;
import android.hardware.SensorPrivacyManager;
import android.hardware.usb.IUsbManager;
import android.hardware.usb.UsbDevice;
import android.media.metrics.IMediaMetricsManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.DropBoxManager;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.UserHandle;

import com.android.internal.os.IDropBoxManagerService;

import java.security.SecureRandom;
import java.util.Base64;
import java.util.Collections;
import java.util.List;

/**
 * Services that every device publishes and that have little to say here: an
 * app asks Context.getSystemService for their managers and uses them without
 * a null check. Each answers what its system service answers an ordinary app
 * on a device without the hardware, a second profile or a stored record.
 */
final class HostSmallServices {
    private HostSmallServices() {}

    static void register() {
        HostServiceManager.register("grammatical_inflection", new GrammaticalInflection().asBinder());
        HostServiceManager.register("crossprofileapps", new CrossProfileApps().asBinder());
        HostServiceManager.register("dropbox", new DropBox().asBinder());
        HostServiceManager.register("media_metrics", new MediaMetrics().asBinder());
        HostServiceManager.register("usb", new Usb().asBinder());
        HostServiceManager.register("sensor_privacy", new SensorPrivacy().asBinder());
    }

    private static SecurityException denied(String permission) {
        return new SecurityException("Neither user " + Binder.getCallingUid() + " nor current process has " + permission + ".");
    }

    /** No grammatical gender is chosen for the system; an app's own choice lives in its configuration. */
    private static final class GrammaticalInflection extends IGrammaticalInflectionManager.Default {
        private final Binder binder = new Binder("android.app.IGrammaticalInflectionManager");

        GrammaticalInflection() {
            binder.attachInterface(this, "android.app.IGrammaticalInflectionManager");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public int getSystemGrammaticalGender(AttributionSource source, int user) {
            throw denied("android.permission.READ_SYSTEM_GRAMMATICAL_GENDER");
        }

        @Override
        public void setSystemWideGrammaticalGender(int gender, int user) {
            throw denied("android.permission.CHANGE_CONFIGURATION");
        }
    }

    /** One profile. */
    private static final class CrossProfileApps extends ICrossProfileApps.Default {
        private final Binder binder = new Binder("android.content.pm.ICrossProfileApps");

        CrossProfileApps() {
            binder.attachInterface(this, "android.content.pm.ICrossProfileApps");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public List<UserHandle> getTargetUserProfiles(String callingPackage) {
            return Collections.emptyList();
        }
    }

    /** Records are taken and not kept; reading them needs READ_LOGS. */
    private static final class DropBox extends IDropBoxManagerService.Default {
        private final Binder binder = new Binder("com.android.internal.os.IDropBoxManagerService");

        DropBox() {
            binder.attachInterface(this, "com.android.internal.os.IDropBoxManagerService");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public void addFile(String tag, ParcelFileDescriptor file, int flags) {
            try {
                file.close();
            } catch (java.io.IOException ignored) {
                // closed all the same
            }
        }

        @Override
        public boolean isTagEnabled(String tag) {
            return true;
        }

        @Override
        public DropBoxManager.Entry getNextEntry(String tag, long millis, String callingPackage) {
            throw denied("android.permission.READ_LOGS");
        }

        @Override
        public DropBoxManager.Entry getNextEntryWithAttribution(String tag, long millis, String callingPackage, String attributionTag) {
            throw denied("android.permission.READ_LOGS");
        }
    }

    /** Session names as MediaMetricsManagerService makes them; the reports go nowhere. */
    private static final class MediaMetrics extends IMediaMetricsManager.Default {
        private final Binder binder = new Binder(IMediaMetricsManager.DESCRIPTOR);
        private final SecureRandom random = new SecureRandom();

        MediaMetrics() {
            binder.attachInterface(this, IMediaMetricsManager.DESCRIPTOR);
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        private String session() {
            byte[] bytes = new byte[12];
            random.nextBytes(bytes);
            return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes);
        }

        @Override
        public String getPlaybackSessionId(int user) {
            return session();
        }

        @Override
        public String getRecordingSessionId(int user) {
            return session();
        }

        @Override
        public String getTranscodingSessionId(int user) {
            return session();
        }

        @Override
        public String getEditingSessionId(int user) {
            return session();
        }

        @Override
        public String getBundleSessionId(int user) {
            return session();
        }
    }

    /** No USB device or accessory reaches the apps. */
    private static final class Usb extends IUsbManager.Default {
        private final Binder binder = new Binder("android.hardware.usb.IUsbManager");

        Usb() {
            binder.attachInterface(this, "android.hardware.usb.IUsbManager");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public void getDeviceList(Bundle devices) {}

        @Override
        public ParcelFileDescriptor openDevice(String name, String packageName) {
            throw new IllegalArgumentException("device " + name + " does not exist or is restricted");
        }

        @Override
        public boolean hasDevicePermission(UsbDevice device, String packageName) {
            return false;
        }

        @Override
        public int getGadgetHalVersion() {
            return -1;  // UsbManager.GADGET_HAL_NOT_SUPPORTED
        }

        @Override
        public int getUsbHalVersion() {
            return -1;  // UsbManager.USB_HAL_NOT_SUPPORTED
        }
    }

    /** No system switch turns the camera or the microphone off: Windows has its own. */
    private static final class SensorPrivacy extends ISensorPrivacyManager.Default {
        private final Binder binder = new Binder(ISensorPrivacyManager.DESCRIPTOR);

        SensorPrivacy() {
            binder.attachInterface(this, ISensorPrivacyManager.DESCRIPTOR);
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public int getToggleSensorPrivacyState(int toggleType, int sensor) {
            return SensorPrivacyManager.StateTypes.DISABLED;
        }

        @Override
        public List<String> getCameraPrivacyAllowlist() {
            return Collections.emptyList();
        }
    }
}
