// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IGrammaticalInflectionManager;
import android.app.StatusBarManager;
import android.app.slice.ISliceManager;
import android.app.slice.SliceSpec;
import android.content.AttributionSource;
import android.content.ComponentName;
import android.content.pm.ICrossProfileApps;
import android.content.pm.PackageManager;
import android.graphics.drawable.Icon;
import android.hardware.IConsumerIrService;
import android.hardware.ISensorPrivacyManager;
import android.hardware.SensorPrivacyManager;
import android.hardware.usb.IUsbManager;
import android.hardware.usb.UsbDevice;
import android.content.pm.verify.domain.DomainVerificationInfo;
import android.content.pm.verify.domain.DomainVerificationUserState;
import android.content.pm.verify.domain.IDomainVerificationManager;
import android.media.IMediaCommunicationService;
import android.media.MediaParceledListSlice;
import android.media.metrics.IMediaMetricsManager;
import android.net.Uri;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.DropBoxManager;
import android.os.IBinder;
import android.os.IDeviceIdentifiersPolicyService;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;
import android.os.UserHandle;

import com.android.internal.os.IDropBoxManagerService;
import com.android.internal.statusbar.IAddTileResultCallback;
import com.android.internal.statusbar.IStatusBarService;

import java.security.SecureRandom;
import java.util.Base64;
import java.util.Collections;
import java.util.List;
import java.util.Map;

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
        HostServiceManager.register(HostTelephonyRegistry.SERVICE, new HostTelephonyRegistry().asBinder());
        HostServiceManager.register("device_identifiers", new DeviceIdentifiers().asBinder());
        HostServiceManager.register("media_communication", new MediaCommunication().asBinder());
        HostServiceManager.register("domain_verification", new DomainVerification().asBinder());
        HostServiceManager.register("statusbar", new StatusBar().asBinder());
        HostServiceManager.register("consumer_ir", new ConsumerIr().asBinder());
        HostServiceManager.register("slice", new Slices().asBinder());
    }

    private static SecurityException denied(String permission) {
        return new SecurityException("Neither user " + Binder.getCallingUid() + " nor current process has " + permission + ".");
    }

    /**
     * StatusBarManagerService while no system UI is connected to it: there is no panel to open or
     * close and no quick settings, so a tile is never listening and one cannot be added. Apps with a
     * tile ask from anywhere (TileService.requestListeningState at each change of their own state).
     */
    private static final class StatusBar extends IStatusBarService.Default {
        private final Binder binder = new Binder("com.android.internal.statusbar.IStatusBarService");

        StatusBar() {
            binder.attachInterface(this, "com.android.internal.statusbar.IStatusBarService");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        private static void own(ComponentName component) {
            if (!HostActivityLauncher.packageName().equals(component.getPackageName())) {
                throw new SecurityException("Component " + component + " is not of the calling package");
            }
        }

        @Override
        public void requestTileServiceListeningState(ComponentName component, int user) {
            own(component);
        }

        @Override
        public void requestAddTile(ComponentName component, CharSequence label, Icon icon, int user, IAddTileResultCallback callback)
                throws RemoteException {
            own(component);
            callback.onTileRequest(StatusBarManager.TILE_ADD_REQUEST_ERROR_NO_STATUS_BAR_SERVICE);
        }

        @Override
        public int[] getDisableFlags(IBinder token, int user) {
            throw denied("android.permission.STATUS_BAR");
        }

        @Override
        public void disable(int what, IBinder token, String pkg) {
            throw denied("android.permission.STATUS_BAR");
        }

        @Override
        public void disable2(int what, IBinder token, String pkg) {
            throw denied("android.permission.STATUS_BAR");
        }
    }

    /** No infrared emitter; the service is there on every device. */
    private static final class ConsumerIr extends IConsumerIrService.Default {
        private final Binder binder = new Binder("android.hardware.IConsumerIrService");

        ConsumerIr() {
            binder.attachInterface(this, "android.hardware.IConsumerIrService");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public void transmit(String packageName, int frequency, int[] pattern) {
            throw new UnsupportedOperationException("IR emitter not available");
        }

        @Override
        public int[] getCarrierFrequencies() {
            throw new UnsupportedOperationException("IR emitter not available");
        }
    }

    /** No launcher or assistant that shows slices: none is ever pinned, and only the app's own are open to it. */
    private static final class Slices extends ISliceManager.Default {
        private final Binder binder = new Binder("android.app.slice.ISliceManager");

        Slices() {
            binder.attachInterface(this, "android.app.slice.ISliceManager");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public Uri[] getPinnedSlices(String pkg) {
            return new Uri[0];
        }

        @Override
        public SliceSpec[] getPinnedSpecs(Uri uri, String pkg) {
            throw new IllegalStateException("Slice " + uri + " not pinned");
        }

        @Override
        public int checkSlicePermission(Uri uri, String callingPackage, int pid, int uid, String[] autoGrantPermissions) {
            return uid == android.os.Process.myUid() ? PackageManager.PERMISSION_GRANTED : PackageManager.PERMISSION_DENIED;
        }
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

    /** Build.getSerial: identifiers of the device are for its owner's and the carrier's apps, as since Android 10. */
    private static final class DeviceIdentifiers extends IDeviceIdentifiersPolicyService.Default {
        private final Binder binder = new Binder("android.os.IDeviceIdentifiersPolicyService");

        DeviceIdentifiers() {
            binder.attachInterface(this, "android.os.IDeviceIdentifiersPolicyService");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public String getSerial() {
            return getSerialForPackage(null, null);
        }

        @Override
        public String getSerialForPackage(String callingPackage, String callingFeatureId) {
            android.content.pm.ApplicationInfo app = HostActivityLauncher.applicationInfo();
            if (app != null && app.targetSdkVersion < Build.VERSION_CODES.Q
                    && HostPermissions.holds(android.Manifest.permission.READ_PHONE_STATE, app.uid)) {
                return Build.UNKNOWN;
            }
            throw new SecurityException("getSerial: The user " + android.os.Process.myUid()
                    + " does not meet the requirements to access device identifiers.");
        }
    }

    /** Media2 sessions of other apps: none. */
    private static final class MediaCommunication extends IMediaCommunicationService.Default {
        private final Binder binder = new Binder("android.media.IMediaCommunicationService");

        MediaCommunication() {
            binder.attachInterface(this, "android.media.IMediaCommunicationService");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public MediaParceledListSlice getSession2Tokens(int user) {
            return MediaParceledListSlice.emptyList();
        }
    }

    /**
     * No link is verified to belong to an app: links open in the Windows
     * user's browser ({@link HostDesktop}). An app asks for its own state only.
     */
    private static final class DomainVerification extends IDomainVerificationManager.Default {
        private final Binder binder = new Binder("android.content.pm.verify.domain.IDomainVerificationManager");

        DomainVerification() {
            binder.attachInterface(this, "android.content.pm.verify.domain.IDomainVerificationManager");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public DomainVerificationUserState getDomainVerificationUserState(String packageName, int user) {
            HostPackageManager packages = HostActivityLauncher.packages();
            Map<String, Integer> hosts = packages == null ? null : packages.webHosts(packageName);
            if (hosts == null) {
                // DomainVerificationManager.ERROR_NAME_NOT_FOUND
                throw new android.os.ServiceSpecificException(1, packageName);
            }
            return hosts.isEmpty() ? null : new DomainVerificationUserState(java.util.UUID.nameUUIDFromBytes(packageName.getBytes(java.nio.charset.StandardCharsets.UTF_8)),
                    packageName, UserHandle.of(user), true, hosts);
        }

        @Override
        public DomainVerificationInfo getDomainVerificationInfo(String packageName) {
            throw denied("android.permission.DOMAIN_VERIFICATION_AGENT");
        }

        @Override
        public List<String> queryValidVerificationPackageNames() {
            throw denied("android.permission.DOMAIN_VERIFICATION_AGENT");
        }
    }
}
