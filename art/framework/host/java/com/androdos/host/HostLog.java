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
        synchronized (CALLS) {
            CALLS.add(call);
        }
    }

    public static List<String> calls() {
        synchronized (CALLS) {
            return Collections.unmodifiableList(new ArrayList<>(CALLS));
        }
    }
}
