// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Ordered record of calls the app process makes into AndroDos host services
 * (A1 step 3). The probe prints it, so every service call is visible in the
 * Windows evidence and an unexpected one can be rejected by review.
 */
public final class HostLog {
    private static final List<String> CALLS = new ArrayList<>();

    private HostLog() {}

    static void record(String call) {
        String kept = withoutPosition(call);
        synchronized (CALLS) {
            CALLS.add(kept);
        }
    }

    /**
     * {@code text} without any position: apps put the one they got into geo:
     * links, map addresses and notifications, and this record can reach the
     * log of a run and a problem report.
     */
    static String withoutPosition(String text) {
        if (text == null || text.indexOf('.') < 0 || text.indexOf(',') < 0 && text.indexOf('%') < 0 && text.indexOf(':') < 0) {
            return text;
        }
        return Positions.PAIR.matcher(text).replaceAll("(position)");
    }

    /** Two numbers with a fraction side by side, as they are or percent-encoded. */
    private static final class Positions {
        static final java.util.regex.Pattern PAIR = java.util.regex.Pattern.compile(
                "[-+]?\\d{1,3}\\.\\d+\\s*(?:,|;|%2[Cc]|%3[Bb]|[-+](?=\\d))(?:\\s|%20|\\+)*[-+]?\\d{1,3}\\.\\d+");
    }

    public static List<String> calls() {
        synchronized (CALLS) {
            return Collections.unmodifiableList(new ArrayList<>(CALLS));
        }
    }
}
