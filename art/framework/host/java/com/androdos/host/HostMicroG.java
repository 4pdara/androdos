// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.Signature;
import android.content.pm.SigningInfo;
import android.os.Bundle;

import java.security.MessageDigest;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Set;

/**
 * microG as a system app, only when the user turned it on
 * (art/framework/MICROG-HOST.md). Two rules, both only for packages really
 * signed with microG's own key (the engine's installer verified it):
 * <ul>
 * <li><b>No attestation.</b> microG's SafetyNet, DroidGuard and Play Integrity
 *     services are removed at install, so nothing can bind to them, microG
 *     itself included: an app that asks is told the service is not there, as
 *     on a device without it. AndroDos never produces a device verdict.</li>
 * <li><b>The certificate apps look for.</b> Google's client library, inside
 *     apps, accepts {@code com.google.android.gms} only with Google's
 *     certificate. As the Android systems microG supports do, PackageManager
 *     answers apps with the certificate microG states in its manifest
 *     ({@code fake-signature}, with the FAKE_PACKAGE_SIGNATURE permission it
 *     requests). No other package gets this. Permissions, updates and the
 *     engine's own checks keep using microG's real certificate.</li>
 * </ul>
 */
final class HostMicroG {
    private static final Set<String> PACKAGES = new HashSet<>(Arrays.asList("com.google.android.gms", "com.android.vending"));
    /** SHA-256 of microG's signing certificate (microg.org). */
    private static final String KEY = "9bd06727e62796c0130eb6dab39b73157451582cbd138e86c468acc395d14165";
    private static final String PERMISSION = "android.permission.FAKE_PACKAGE_SIGNATURE";
    private static final Set<String> ATTESTATION = new HashSet<>(Arrays.asList(
            "com.google.android.gms.safetynet.service.START",
            "com.google.android.gms.droidguard.service.INIT",
            "com.google.android.gms.droidguard.service.PING",
            "com.google.android.gms.droidguard.service.START",
            "com.google.android.play.core.integrityservice.BIND_INTEGRITY_SERVICE",
            "com.google.android.play.core.expressintegrityservice.BIND_EXPRESS_INTEGRITY_SERVICE"));

    private HostMicroG() {}

    static boolean is(PackageParser.Package parsed) {
        Signature[] signers = parsed.mSigningDetails == null ? null : parsed.mSigningDetails.signatures;
        return PACKAGES.contains(parsed.packageName) && signers != null && signers.length == 1 && KEY.equals(sha256(signers[0]));
    }

    /** At install, before any of the package's code runs. */
    static void prepare(PackageParser.Package parsed) {
        if (!is(parsed)) {
            return;
        }
        for (Iterator<PackageParser.Service> services = parsed.services.iterator(); services.hasNext(); ) {
            PackageParser.Service service = services.next();
            for (PackageParser.ServiceIntentInfo filter : service.intents) {
                boolean attests = false;
                for (int i = 0; i < filter.countActions(); i++) {
                    attests |= ATTESTATION.contains(filter.getAction(i));
                }
                // DummyService answers "not available" for whatever microG lacks: it stays.
                if (attests && !service.className.endsWith(".DummyService")) {
                    services.remove();
                    System.err.println("ANDRODOS_MICROG attestation service removed package=" + parsed.packageName + " service=" + service.className);
                    break;
                }
            }
        }
        Signature stated = stated(parsed);
        System.err.println("ANDRODOS_MICROG package=" + parsed.packageName + " signer=" + KEY + " presented=" + (stated == null ? "own" : sha256(stated)));
        System.err.flush();
    }

    /** In microG's own process, before any of its code runs. */
    static void start(PackageParser.Package main) {
        if (is(main)) {
            HostMicroGNetwork.start();
        }
    }

    /** The answer to an app when the user has not agreed to a Google account ({@link HostAccountManager} says it to them). */
    static final String NOT_AGREED = "androdos:google-account-off";

    /**
     * Whether microG, in its own process, may sign in: its device registration
     * is on, by the user's choice in AndroDos (the /system/etc/microg.xml the
     * manager writes) or in microG's own settings. Without it Google refuses
     * the account only after its password.
     */
    static boolean signsIn(HostSystemApps.SystemApp app) {
        if (!is(app.parsed)) {
            return true;
        }
        android.net.Uri uri = android.net.Uri.parse("content://" + app.packageName + ".microg.settings/check-in");
        try (android.database.Cursor row = android.app.ActivityThread.currentApplication().getContentResolver()
                .query(uri, new String[] {"checkin_enable_service"}, null, null, null)) {
            return row == null || !row.moveToFirst() || row.getInt(0) != 0;
        } catch (RuntimeException e) {
            HostLog.record("microg.settings " + e);
            return true;  // its own screen says what is wrong
        }
    }

    /** What apps see of the package's certificate. */
    static void present(PackageParser.Package parsed, PackageInfo info, long flags) {
        Signature stated = info != null && is(parsed) ? stated(parsed) : null;
        if (stated == null) {
            return;
        }
        if ((flags & PackageManager.GET_SIGNATURES) != 0) {
            info.signatures = new Signature[] {stated};
        }
        if ((flags & PackageManager.GET_SIGNING_CERTIFICATES) != 0) {
            try {
                info.signingInfo = new SigningInfo(new android.content.pm.SigningDetails(new Signature[] {stated},
                        android.content.pm.SigningDetails.SignatureSchemeVersion.SIGNING_BLOCK_V2));
            } catch (java.security.cert.CertificateException e) {
                System.err.println("ANDRODOS_MICROG unusable certificate " + e);
            }
        }
    }

    private static Signature stated(PackageParser.Package parsed) {
        Bundle meta = parsed.mAppMetaData;
        String text = meta == null || !parsed.requestedPermissions.contains(PERMISSION) ? null : meta.getString("fake-signature");
        try {
            return text == null ? null : new Signature(text);
        } catch (IllegalArgumentException e) {
            return null;
        }
    }

    private static String sha256(Signature signature) {
        try {
            StringBuilder text = new StringBuilder();
            for (byte b : MessageDigest.getInstance("SHA-256").digest(signature.toByteArray())) {
                text.append(Character.forDigit((b >> 4) & 15, 16)).append(Character.forDigit(b & 15, 16));
            }
            return text.toString();
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
