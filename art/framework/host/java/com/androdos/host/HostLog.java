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
        String kept = withoutAddress(withoutPosition(withoutLink(call)));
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
        if (text == null || text.indexOf('.') == text.lastIndexOf('.')) {
            return text;
        }
        return Positions.PAIR.matcher(text).replaceAll("(position)");
    }

    /**
     * {@code text} with no more of a link than its scheme and host: the rest
     * can hold the code of a sign-in that came back from the browser, a mail
     * address or a phone number. The addresses of content and files stay.
     */
    static String withoutLink(String text) {
        if (text == null || text.indexOf(':') < 0) {
            return text;
        }
        java.util.regex.Matcher m = Links.ONE.matcher(text);
        StringBuffer kept = new StringBuffer();
        while (m.find()) {
            String host = m.group(3) == null ? "" : m.group(3);
            boolean own = Links.OWN.contains(m.group(2).toLowerCase(java.util.Locale.ROOT));
            m.appendReplacement(kept, java.util.regex.Matcher.quoteReplacement(own ? m.group()
                    : m.group(1) + m.group(2) + ":" + (host.indexOf('@') < 0 ? host : "//") + "(link)"));
        }
        return m.appendTail(kept).toString();
    }

    /** {@code text} without any Bluetooth address, which names a device of the user's. */
    static String withoutAddress(String text) {
        if (text == null || text.indexOf(':') < 0) {
            return text;
        }
        return Addresses.ONE.matcher(text).replaceAll("(address)");
    }

    /** scheme://host and what follows, scheme:/path, and an intent's data of any other form (mailto:, tel:). */
    private static final class Links {
        static final java.util.regex.Pattern ONE = java.util.regex.Pattern.compile(
                "(\\bdat=|(?<![\\w.+-]))([A-Za-z][A-Za-z0-9+.-]+):(?:(//[^/?#\\s,\\]}]*)(?:[/?#][^\\s,\\]}]*)|/[^/\\s][^\\s,\\]}]*|(?<=dat=[A-Za-z0-9+.-]{2,40}:)[^/\\s][^\\s]*)");
        static final java.util.Set<String> OWN = new java.util.HashSet<>(java.util.Arrays.asList("content", "file", "android.resource", "package"));
    }

    /** AA:BB:CC:DD:EE:FF. */
    private static final class Addresses {
        static final java.util.regex.Pattern ONE = java.util.regex.Pattern.compile("\\p{XDigit}{2}(?::\\p{XDigit}{2}){5}");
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
