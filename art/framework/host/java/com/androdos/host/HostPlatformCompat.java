/*
 * Copyright 2026 AndroDos contributors
 * SPDX-License-Identifier: Apache-2.0
 */
package com.androdos.host;

import android.app.ActivityThread;
import android.compat.Compatibility;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.os.Binder;
import android.os.IBinder;
import com.android.internal.compat.AndroidBuildClassifier;
import com.android.internal.compat.IPlatformCompat;
import com.android.server.compat.config.Change;
import com.android.server.compat.config.Config;
import com.android.server.compat.config.XmlParser;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import org.xmlpull.v1.XmlPullParser;
import org.xmlpull.v1.XmlSerializer;

/**
 * The app's compat changes, as system_server computes them for
 * {@code bindApplication}: ActivityManagerService.attachApplicationLocked asks
 * PlatformCompat for {@code getDisabledChanges} and {@code getLoggableChanges}
 * of the app's ApplicationInfo, and the app process installs them
 * (AppCompatCallbacks), so {@code Compatibility.isChangeEnabled} answers by the
 * app's target SDK (a {@code @EnabledAfter}/{@code @EnabledSince} change is off
 * for an older target, a {@code @Disabled} change is off). Without them every
 * change was enabled for every app (Termux, target SDK 28, failed
 * PendingIntent's FLAG_IMMUTABLE check, which Android applies from 31).
 *
 * <p>The changes are the platform build's: the change-id annotation
 * processor writes one {@code <Class>_compat_config.xml} per class, which are
 * in this runtime's framework.jar (framework and services classes); the build's
 * {@code process-compat-config} merges them into
 * {@code /system/etc/compatconfig} as the device config, each
 * {@code compat-change} element with its attributes and nothing else (its
 * {@code meta-data} is stripped). That device form is made here, read by the
 * original {@code XmlParser}, and its changes are the original
 * {@code CompatChange} objects of the original {@code CompatConfig}, which
 * computes both lists. No overrides: a fresh device has no
 * {@code /data/misc/appcompat} file.
 */
final class HostPlatformCompat {
    static final String SERVICE = "platform_compat";
    /**
     * calendar-provider-compat-config.xml of a device (CalendarProvider2's one
     * change, {@code @Disabled}): its jar has no such file, and an unknown
     * change is an enabled one, with which the provider refuses the columns
     * with expressions that calendar apps ask for.
     */
    private static final String CALENDAR = "<config><compat-change disabled=\"true\" id=\"143231523\" name=\"ENFORCE_STRICT_QUERY_BUILDER\"/></config>";
    private static final String SUFFIX = "_compat_config.xml";
    private static final Comparator<ZipEntry> BY_NAME = new Comparator<ZipEntry>() {
        @Override
        public int compare(ZipEntry a, ZipEntry b) {
            return a.getName().compareTo(b.getName());
        }
    };

    /** The two lists bindApplication takes (sorted, as CompatConfig returns them). */
    static final class Changes {
        final long[] disabled;
        final long[] loggable;

        Changes(long[] disabled, long[] loggable) {
            this.disabled = disabled;
            this.loggable = loggable;
        }
    }

    private HostPlatformCompat() {}

    /**
     * {@code IPlatformCompat} for code that asks about its caller by UID or
     * package ({@code CompatChanges}): the providers and services in this
     * process are called by its app, whose list this is.
     */
    static final class Service extends IPlatformCompat.Default {
        private final Binder binder = new Binder("com.android.internal.compat.IPlatformCompat");

        Service() {
            binder.attachInterface(this, "com.android.internal.compat.IPlatformCompat");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        @Override
        public boolean isChangeEnabled(long change, ApplicationInfo app) {
            return Compatibility.isChangeEnabled(change);
        }

        @Override
        public boolean isChangeEnabledByPackageName(long change, String packageName, int userId) {
            return Compatibility.isChangeEnabled(change);
        }

        @Override
        public boolean isChangeEnabledByUid(long change, int uid) {
            return Compatibility.isChangeEnabled(change);
        }
    }

    static Changes forApplication(ApplicationInfo app) {
        try {
            Class<?> configClass = Class.forName("com.android.server.compat.CompatConfig");
            Class<?> changeClass = Class.forName("com.android.server.compat.CompatChange");
            Constructor<?> constructor = configClass.getDeclaredConstructor(AndroidBuildClassifier.class, Context.class);
            constructor.setAccessible(true);
            Context context = ActivityThread.currentActivityThread().getSystemContext();
            Object config = constructor.newInstance(new AndroidBuildClassifier(), context);
            Method addChange = configClass.getDeclaredMethod("addChange", changeClass);
            addChange.setAccessible(true);
            Constructor<?> fromConfig = changeClass.getConstructor(Change.class);
            int files = 0;
            int changes = 0;
            try (ZipFile framework = new ZipFile(HostSystemApps.FRAMEWORK)) {
                List<ZipEntry> entries = new ArrayList<>();
                for (ZipEntry entry : Collections.list(framework.entries())) {
                    if (!entry.isDirectory() && entry.getName().endsWith(SUFFIX)) {
                        entries.add(entry);
                    }
                }
                // No lambda: D8 would add a synthetic class the host build does not admit.
                Collections.sort(entries, BY_NAME);
                for (ZipEntry entry : entries) {
                    byte[] device;
                    try (InputStream in = framework.getInputStream(entry)) {
                        device = deviceConfig(in);
                    }
                    // CompatConfig.readConfig: each change of the file, by id.
                    Config parsed = XmlParser.read(new ByteArrayInputStream(device));
                    for (Change change : parsed.getCompatChange()) {
                        addChange.invoke(config, fromConfig.newInstance(change));
                        changes++;
                    }
                    files++;
                }
            }
            for (Change change : XmlParser.read(new ByteArrayInputStream(CALENDAR.getBytes(StandardCharsets.UTF_8))).getCompatChange()) {
                addChange.invoke(config, fromConfig.newInstance(change));
            }
            if (changes == 0) {
                throw new IllegalStateException("no compat changes in " + HostSystemApps.FRAMEWORK);
            }
            Method disabledOf = configClass.getDeclaredMethod("getDisabledChanges", ApplicationInfo.class);
            Method loggableOf = configClass.getDeclaredMethod("getLoggableChanges", ApplicationInfo.class);
            disabledOf.setAccessible(true);
            loggableOf.setAccessible(true);
            long[] disabled = (long[]) disabledOf.invoke(config, app);
            long[] loggable = (long[]) loggableOf.invoke(config, app);
            report("ANDRODOS_APP_COMPAT_CONFIG files=" + files + " changes=" + changes + " target_sdk="
                    + app.targetSdkVersion + " disabled=" + disabled.length + " loggable=" + loggable.length);
            return new Changes(disabled, loggable);
        } catch (Exception e) {
            Throwable cause = e instanceof java.lang.reflect.InvocationTargetException && e.getCause() != null ? e.getCause() : e;
            throw new IllegalStateException("platform compat config: " + cause, cause);
        }
    }

    /** process-compat-config's strip_config_for_device: compat-change elements with their attributes. */
    private static byte[] deviceConfig(InputStream in) throws Exception {
        XmlPullParser parser = android.util.Xml.newPullParser();
        parser.setInput(in, null);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        XmlSerializer serializer = android.util.Xml.newSerializer();
        serializer.setOutput(out, StandardCharsets.UTF_8.name());
        serializer.startDocument(StandardCharsets.UTF_8.name(), null);
        serializer.startTag(null, "config");
        for (int type = parser.next(); type != XmlPullParser.END_DOCUMENT; type = parser.next()) {
            // Only the root's children: <config><compat-change ...><meta-data .../></compat-change></config>.
            if (type != XmlPullParser.START_TAG || parser.getDepth() != 2) {
                continue;
            }
            if (!"compat-change".equals(parser.getName())) {
                throw new IOException("unexpected element " + parser.getName());
            }
            serializer.startTag(null, "compat-change");
            for (int i = 0; i < parser.getAttributeCount(); i++) {
                serializer.attribute(null, parser.getAttributeName(i), parser.getAttributeValue(i));
            }
            serializer.endTag(null, "compat-change");
        }
        serializer.endTag(null, "config");
        serializer.endDocument();
        return out.toByteArray();
    }

    private static void report(String line) {
        System.err.println(line);
        System.err.flush();
    }
}
